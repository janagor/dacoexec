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
#include <dacoexec/detail/deflate/decode_table.hpp>
#include <dacoexec/detail/deflate/dynamic_header.hpp>
#include <dacoexec/detail/deflate/input_bits.hpp>
#include <dacoexec/detail/deflate/matches.hpp>
#include <dacoexec/detail/lz77/window.hpp>
#include <dacoexec/result.hpp>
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
  using io = codec::step_io;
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
  unsigned stored_ = 0;
  codeword prefix_{};
  std::uint64_t token_start_ = 0;
  std::uint64_t distance_start_ = 0;
  unsigned symbol_ = 0;
  unsigned length_ = 0;
  std::array<std::byte, lz77::max_length> buffer_{};
  std::size_t drained_ = 0;

  static constexpr auto more() noexcept -> outcome { return outcome::success(step_status::yielded); }

  static constexpr auto invalid(field operation, std::uint64_t offset) noexcept -> outcome
  { return outcome::fail({ errc::invalid_payload, operation, offset }); }

  auto read(io &pages, unsigned width, field operation, auto consume) noexcept -> outcome
  {
    auto const position = pages.state_.progress_.bit_offset_;
    auto const part = bits_.read(pages, width, operation);
    if (auto const *error = part.error_if()) { return outcome::fail(*error); }
    if (!part.value_if()->has_value()) { return outcome::success(step_status::need_input); }
    return consume(**part.value_if(), position);
  }

  auto symbol(io &pages, decode_table const &table, field operation, auto consume) noexcept -> outcome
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

  auto header(io &pages) noexcept -> outcome
  {
    return read(pages, 3, field::block_type, [&](unsigned flags, std::uint64_t start) noexcept -> outcome {
      final_ = (flags & 1U) != 0;
      auto const type = flags >> 1U;
      if (type > 2) { return invalid(field::block_type, start + 1); }
      auto const counted = codec::advance_count(pages.state_.progress_.blocks_, 1, field::block_count);
      if (auto const *error = counted.error_if()) { return outcome::fail(*error); }
      dynamic_ = type == 2;
      if (type == 0) {
        auto const aligned = bits_.align(pages);
        if (auto const *error = aligned.error_if()) { return outcome::fail(*error); }
        next_ = stage::stored_length;
      } else if (dynamic_) {
        tables_.reset();
        next_ = stage::dynamic;
      } else {
        next_ = stage::literal;
      }
      return more();
    });
  }

  void end_block() noexcept { next_ = final_ ? stage::finish : stage::header; }

  auto stored_header(io &pages) noexcept -> outcome
  {
    auto const first = next_ == stage::stored_length;
    return read(pages,
      max_field_bits,
      first ? field::stored_length : field::stored_complement,
      [&](unsigned value, std::uint64_t start) noexcept -> outcome {
        if (first) {
          stored_ = value;
          next_ = stage::complement;
          return more();
        }
        if ((stored_ ^ value) != ((1U << max_field_bits) - 1U)) { return invalid(field::stored_complement, start); }
        auto const held = reserve(pages.state_.progress_, stored_, field::stored_length, start - max_field_bits);
        if (auto const *error = held.error_if()) { return outcome::fail(*error); }
        if (stored_ == 0) {
          end_block();
        } else {
          next_ = stage::stored;
        }
        return more();
      });
  }

  auto stored(io &pages, auto &checksum) noexcept -> outcome
  {
    if (pages.input_.empty()) { return pages.missing(errc::truncated_input, field::body); }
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
    if (stored_ == 0) { end_block(); }
    return more();
  }

  auto publish(io &pages, auto &checksum) noexcept -> outcome
  {
    checksum.update(std::span(buffer_).first(length_));
    pages.state_.progress_.decoded_bytes_ += length_;
    drained_ = 0;
    next_ = stage::drain;
    return more();
  }

  auto literal(io &pages, auto &checksum) noexcept -> outcome
  {
    return symbol(pages,
      dynamic_ ? tables_.literals_ : fixed_literal_table,
      field::literal_length,
      [&](unsigned value, std::uint64_t start) noexcept -> outcome {
        if (value == end_of_block) {
          end_block();
          return more();
        }
        if (value < end_of_block) {
          auto const held = reserve(pages.state_.progress_, 1, field::literal_length, start);
          if (auto const *error = held.error_if()) { return outcome::fail(*error); }
          buffer_.front() = static_cast<std::byte>(value);
          length_ = 1;
          history_.push(buffer_.front());
          return publish(pages, checksum);
        }
        token_start_ = start;
        symbol_ = value;
        next_ = stage::length_extra;
        return more();
      });
  }

  auto extra(io &pages, auto const &ranges, field operation, auto consume) noexcept -> outcome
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

  auto copy(io &pages, unsigned distance, auto &checksum) noexcept -> outcome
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
    return publish(pages, checksum);
  }

  auto drain(io &pages) noexcept -> outcome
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
  auto run(io &pages, work_quota &work, auto &checksum) noexcept -> outcome
  {
    while (work != 0) {
      --work;
      auto const status = advance(pages, checksum);
      if (!status.has_value() || *status.value_if() != step_status::yielded) { return status; }
    }
    return more();
  }

private:
  // Exactly one bounded transition. A yielded result permits another
  // transition when the enclosing stream still has quota.
  auto advance(io &pages, auto &checksum) noexcept -> outcome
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
        length_ = value;
        next_ = stage::distance;
        return more();
      });
    case stage::distance:
      return symbol(pages,
        dynamic_ ? tables_.distances_ : fixed_distance_table,
        field::match_distance,
        [&](unsigned value, std::uint64_t start) noexcept -> outcome {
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
      auto const aligned = bits_.align(pages);
      if (auto const *error = aligned.error_if()) { return outcome::fail(*error); }
      return outcome::success(step_status::done);
    }
    }
    return outcome::fail({ errc::invalid_state, field::session });
  }
};
}// namespace dacoexec::detail::deflate
#endif
