//! Resumable RFC 1951 payload. Framing and final EOF belong to its caller.
#ifndef DACOEXEC_DEFLATE_PAYLOAD_HPP
#define DACOEXEC_DEFLATE_PAYLOAD_HPP

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <dacoexec/decoder.hpp>
#include <dacoexec/detail/codec/count.hpp>
#include <dacoexec/detail/codec/step.hpp>
#include <dacoexec/detail/codec/trace.hpp>
#include <dacoexec/detail/deflate/decode_table.hpp>
#include <dacoexec/detail/deflate/dynamic_header.hpp>
#include <dacoexec/detail/deflate/input_bits.hpp>
#include <dacoexec/detail/deflate/matches.hpp>
#include <dacoexec/detail/lz77/window.hpp>
#include <dacoexec/result.hpp>
#include <dacoexec/trace.hpp>
#include <span>

namespace dacoexec::detail::deflate {
struct unchecked_stream
{
  static void update([[maybe_unused]] std::span<std::byte const> bytes) noexcept {}
};

struct advertised_window
{
  std::size_t bytes_ = lz77::window_size;
};

class payload
{
  friend class dynamic_reader;
  using outcome = codec::step_result;
  enum class stage : std::uint8_t {
    header,
    dynamic,
    stored_length,
    complement,
    stored,
    literal,
    length_extra,
    distance,
    distance_extra,
    drain,
    finish
  };
  stage next_ = stage::header;
  input_bits bits_{};
  lz77::inflate_window history_{};
  std::size_t window_ = lz77::window_size;
  std::uint64_t limit_ = 0;
  dynamic_reader tables_{};
  bool dynamic_ = false;
  bool final_ = false;
  std::uint64_t block_start_ = 0;
  std::uint64_t block_output_ = 0;
  std::uint64_t stored_start_ = 0;
  unsigned stored_ = 0;
  codeword prefix_{};
  std::uint64_t token_start_ = 0;
  trace::symbol length_info_{};
  std::uint64_t distance_extra_ = 0;
  std::uint64_t distance_start_ = 0;
  unsigned symbol_ = 0;
  unsigned length_ = 0;
  std::array<std::byte, lz77::max_length> buffer_{};
  std::size_t drained_ = 0;

  static constexpr auto more() noexcept -> outcome { return outcome::success(step_status::yielded); }

  static constexpr auto invalid(field operation, std::uint64_t offset) noexcept -> outcome
  { return outcome::fail({ errc::invalid_payload, operation, offset }); }

  auto read(auto &pages, unsigned width, field operation, auto consume) noexcept -> outcome
  {
    auto const position = pages.state_.progress_.bit_offset_;
    auto const part = bits_.read(pages, width, operation);
    if (auto const *error = part.error_if()) { return outcome::fail(*error); }
    if (!part.value_if()->has_value()) { return outcome::success(step_status::need_input); }
    return consume(**part.value_if(), position);
  }

  auto symbol(auto &pages, decode_table const &table, field operation, auto consume) noexcept -> outcome
  {
    auto const start = pages.state_.progress_.bit_offset_ - prefix_.width_;
    if (table.empty()) { return invalid(operation, start); }
    return read(pages, 1, operation, [&](unsigned bit, std::uint64_t) noexcept -> outcome {
      auto const decoded = table.extend(prefix_, bit);
      if (!decoded.has_value()) { return invalid(operation, start); }
      if (!decoded.value_if()->has_value()) { return more(); }
      return consume(**decoded.value_if(), start);
    });
  }

  auto reserve(decode_progress &progress, unsigned count, field operation, std::uint64_t start) const noexcept
    -> result<void>
  {
    if (count > limit_ - progress.reserved_bytes_) {
      return result<void>::fail({ errc::output_limit_exceeded, operation, start });
    }
    progress.reserved_bytes_ += count;
    return result<void>::success();
  }

  auto align(auto &pages, trace::part kind) noexcept -> result<void>
  {
    if constexpr (codec::observed<decltype(pages)>) {
      auto const start = pages.state_.progress_.bit_offset_;
      auto const value = bits_.alignment();
      auto const aligned = bits_.align(pages);
      if (aligned.has_value() && start != pages.state_.progress_.bit_offset_) { pages.block_field(kind, start, value); }
      return aligned;
    }
    return bits_.align(pages);
  }

  auto header(auto &pages) noexcept -> outcome
  {
    return read(pages, 3, field::block_type, [&](unsigned flags, std::uint64_t start) noexcept -> outcome {
      final_ = (flags & 1U) != 0;
      auto const type = flags >> 1U;
      if (type > 2) { return invalid(field::block_type, start + 1); }
      auto const counted = codec::advance_count(pages.state_.progress_.blocks_, 1, field::block_count);
      if (auto const *error = counted.error_if()) { return outcome::fail(*error); }
      if constexpr (codec::observed<decltype(pages)>) {
        block_start_ = start;
        block_output_ = pages.state_.progress_.decoded_bytes_;
        trace::interval const point{ .begin_ = block_output_, .end_ = block_output_ };
        pages.block(
          { start, start }, point, trace::scope{ .layer_ = trace::layer::block, .boundary_ = trace::boundary::begin });
        pages.block(
          { start, start + 1 }, point, trace::field_value{ .part_ = trace::part::final_block, .value_ = flags & 1U });
        pages.block_field(trace::part::block_type, start + 1, type);
      }
      dynamic_ = type == 2;
      if (type == 0) {
        auto const aligned = align(pages, trace::part::alignment);
        if (auto const *error = aligned.error_if()) { return outcome::fail(*error); }
        next_ = stage::stored_length;
      } else if (dynamic_) {
        tables_.reset();
        next_ = stage::dynamic;
      } else {
        if constexpr (codec::observed<decltype(pages)>) {
          pages.install(trace::alphabet::literal_length);
          pages.install(trace::alphabet::distance);
        }
        next_ = stage::literal;
      }
      return more();
    });
  }

  void stored_extent(auto const &pages) const noexcept
  {
    if constexpr (codec::observed<decltype(pages)>) {
      auto const &progress = pages.state_.progress_;
      auto const size = static_cast<unsigned>(progress.decoded_bytes_ - block_output_);
      pages.block({ stored_start_, progress.bit_offset_ },
        { block_output_, progress.decoded_bytes_ },
        trace::token{ .operation_ = trace::operation::stored, .length_ = size });
    }
  }

  void end_block(auto const &pages) noexcept
  {
    if constexpr (codec::observed<decltype(pages)>) {
      auto const &progress = pages.state_.progress_;
      pages.block({ block_start_, progress.bit_offset_ },
        { block_output_, progress.decoded_bytes_ },
        trace::scope{ .layer_ = trace::layer::block, .boundary_ = trace::boundary::end });
    }
    next_ = final_ ? stage::finish : stage::header;
  }

  auto stored_header(auto &pages) noexcept -> outcome
  {
    auto const first = next_ == stage::stored_length;
    return read(pages,
      max_field_bits,
      first ? field::stored_length : field::stored_complement,
      [&](unsigned value, std::uint64_t start) noexcept -> outcome {
        if constexpr (codec::observed<decltype(pages)>) {
          pages.block_field(first ? trace::part::stored_length : trace::part::stored_complement, start, value);
        }
        if (first) {
          stored_ = value;
          next_ = stage::complement;
          return more();
        }
        if ((stored_ ^ value) != ((1U << max_field_bits) - 1U)) { return invalid(field::stored_complement, start); }
        auto const held = reserve(pages.state_.progress_, stored_, field::stored_length, start - max_field_bits);
        if (auto const *error = held.error_if()) { return outcome::fail(*error); }
        if constexpr (codec::observed<decltype(pages)>) { stored_start_ = pages.state_.progress_.bit_offset_; }
        if (stored_ == 0) {
          stored_extent(pages);
          end_block(pages);
        } else {
          next_ = stage::stored;
        }
        return more();
      });
  }

  auto stored(auto &pages, auto &checksum) noexcept -> outcome
  {
    if (pages.input_.empty()) {
      if constexpr (codec::observed<decltype(pages)>) {
        if (pages.state_.final_ && pages.state_.progress_.decoded_bytes_ != block_output_) { stored_extent(pages); }
      }
      return pages.missing(errc::truncated_input, field::body);
    }
    if (pages.output_.empty()) { return outcome::success(step_status::need_output); }
    auto const count = std::min<std::size_t>({ stored_, pages.input_.size(), pages.output_.size(), codec::step_slice });
    auto const bytes = pages.input_.first(count);
    auto const consumed = pages.consume(count);
    if (auto const *error = consumed.error_if()) { return outcome::fail(*error); }
    for (auto byte : bytes) { history_.push(byte); }
    checksum.update(bytes);
    pages.state_.progress_.decoded_bytes_ += count;
    stored_ -= static_cast<unsigned>(count);
    auto const written = pages.drain(bytes);
    if (auto const *error = written.error_if()) { return outcome::fail(*error); }
    if (stored_ == 0) {
      stored_extent(pages);
      end_block(pages);
    }
    return more();
  }

  auto publish(auto &pages, auto &checksum) noexcept -> outcome
  {
    checksum.update(std::span(buffer_).first(length_));
    pages.state_.progress_.decoded_bytes_ += length_;
    drained_ = 0;
    next_ = stage::drain;
    return more();
  }

  auto literal(auto &pages, auto &checksum) noexcept -> outcome
  {
    return symbol(pages,
      dynamic_ ? tables_.literals_ : fixed_literal_table,
      field::literal_length,
      [&](unsigned value, std::uint64_t start) noexcept -> outcome {
        if (value == end_of_block) {
          if constexpr (codec::observed<decltype(pages)>) {
            pages.block_field(trace::part::end_of_block, start, value);
          }
          end_block(pages);
          return more();
        }
        if (value < end_of_block) {
          auto const held = reserve(pages.state_.progress_, 1, field::literal_length, start);
          if (auto const *error = held.error_if()) { return outcome::fail(*error); }
          buffer_.front() = static_cast<std::byte>(value);
          length_ = 1;
          history_.push(buffer_.front());
          auto const status = publish(pages, checksum);
          if constexpr (codec::observed<decltype(pages)>) {
            auto const &progress = pages.state_.progress_;
            auto const end = progress.bit_offset_;
            trace::symbol const code{ value, { start, end }, { end, end } };
            pages.block(code.bits_,
              { progress.decoded_bytes_ - 1, progress.decoded_bytes_ },
              trace::token{ .operation_ = trace::operation::literal, .length_ = 1, .literal_length_ = code });
          }
          return status;
        }
        if constexpr (codec::observed<decltype(pages)>) {
          auto const end = pages.state_.progress_.bit_offset_;
          length_info_ = trace::symbol{ value, { start, end }, { end, end } };
        }
        token_start_ = start;
        symbol_ = value;
        next_ = stage::length_extra;
        return more();
      });
  }

  auto extra(auto &pages, auto const &ranges, field operation, auto consume) noexcept -> outcome
  {
    auto const entry = ranges.lookup(symbol_, operation, pages.state_.progress_.bit_offset_);
    if (auto const *error = entry.error_if()) { return outcome::fail(*error); }
    return read(
      pages, entry.value_if()->width_, operation, [&](unsigned value, std::uint64_t start) noexcept -> outcome {
        auto const expanded = ranges.expand({ symbol_, value }, operation, start);
        if (auto const *error = expanded.error_if()) { return outcome::fail(*error); }
        return consume(*expanded.value_if());
      });
  }

  auto copy(auto &pages, unsigned distance, auto &checksum) noexcept -> outcome
  {
    if (distance > window_ || !history_.valid(distance, length_, length_)) {
      return invalid(field::match_distance, distance_start_);
    }
    auto const held = reserve(pages.state_.progress_, length_, field::match_length, token_start_);
    if (auto const *error = held.error_if()) { return outcome::fail(*error); }
    auto destination = std::span(buffer_).first(length_);
    auto const copied = history_.checked_copy(distance, length_, length_, [&](std::byte byte) noexcept -> void {
      destination.front() = byte;
      destination = destination.subspan(1);
    });
    if (!copied.has_value()) { return invalid(field::match_distance, distance_start_); }
    auto const status = publish(pages, checksum);
    if constexpr (codec::observed<decltype(pages)>) {
      auto const &progress = pages.state_.progress_;
      auto const end = progress.decoded_bytes_;
      auto const start = end - length_;
      trace::symbol const code{
        symbol_, { distance_start_, distance_extra_ }, { distance_extra_, progress.bit_offset_ }
      };
      pages.block({ token_start_, progress.bit_offset_ },
        { start, end },
        trace::token{
          trace::operation::match, length_, length_info_, code, distance, { start - distance, end - distance } });
    }
    return status;
  }

  auto drain(auto &pages) noexcept -> outcome
  {
    if (pages.output_.empty()) { return outcome::success(step_status::need_output); }
    auto const written = pages.drain(std::span(buffer_).first(length_).subspan(drained_));
    if (auto const *error = written.error_if()) { return outcome::fail(*error); }
    drained_ += *written.value_if();
    if (drained_ == length_) { next_ = stage::literal; }
    return more();
  }

public:
  void reset(std::uint64_t limit, advertised_window window = {}) noexcept
  {
    next_ = stage::header;
    bits_ = {};
    prefix_ = {};
    history_.reset();
    window_ = window.bytes_;
    limit_ = limit;
  }

  // Keep quotas explicit across payload and framing. A match is charged
  // once at expansion, then each bounded drain uses a separate unit.
  auto run(auto &pages, work_quota &work, auto &checksum) noexcept -> outcome
  {
    while (work != 0) {
      --work;
      auto const status = advance(pages, checksum);
      if constexpr (codec::observed<decltype(pages)>) {
        if (status.has_value() && pages.stopped()) { return outcome::success(step_status::cancelled); }
      }
      if (!status.has_value() || *status.value_if() != step_status::yielded) { return status; }
    }
    return more();
  }

private:
  // Exactly one bounded transition. A yielded result permits another
  // transition when the enclosing stream still has quota.
  auto advance(auto &pages, auto &checksum) noexcept -> outcome
  {
    switch (next_) {
    case stage::header:
      return header(pages);
    case stage::dynamic: {
      auto const step = tables_.advance(*this, pages);
      if (!step.has_value() || *step.value_if() != step_status::done) { return step; }
      next_ = stage::literal;
      return more();
    }
    case stage::stored_length:
    case stage::complement:
      return stored_header(pages);
    case stage::stored:
      return stored(pages, checksum);
    case stage::literal:
      return literal(pages, checksum);
    case stage::length_extra:
      return extra(pages, length_ranges, field::match_length, [&](unsigned value) noexcept -> outcome {
        if constexpr (codec::observed<decltype(pages)>) {
          length_info_.extra_.end_ = pages.state_.progress_.bit_offset_;
        }
        length_ = value;
        next_ = stage::distance;
        return more();
      });
    case stage::distance:
      return symbol(pages,
        dynamic_ ? tables_.distances_ : fixed_distance_table,
        field::match_distance,
        [&](unsigned value, std::uint64_t start) noexcept -> outcome {
          if constexpr (codec::observed<decltype(pages)>) { distance_extra_ = pages.state_.progress_.bit_offset_; }
          distance_start_ = start;
          symbol_ = value;
          next_ = stage::distance_extra;
          return more();
        });
    case stage::distance_extra:
      return extra(pages, distance_ranges, field::match_distance, [&](unsigned value) noexcept -> outcome {
        return copy(pages, value, checksum);
      });
    case stage::drain:
      return drain(pages);
    case stage::finish: {
      auto const aligned = align(pages, trace::part::padding);
      if (auto const *error = aligned.error_if()) { return outcome::fail(*error); }
      return outcome::success(step_status::done);
    }
    }
    return outcome::fail({ errc::invalid_state, field::session });
  }
};
}// namespace dacoexec::detail::deflate
#endif
