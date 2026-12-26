//! Incremental Zstandard frames with caller-owned block pages and history.
#ifndef DACOEXEC_ZSTD_DECODER_HPP
#define DACOEXEC_ZSTD_DECODER_HPP
#include <dacoexec/detail/codec/step_decoder.hpp>
#include <dacoexec/detail/lz/framing.hpp>
#include <dacoexec/detail/lz/history.hpp>
#include <dacoexec/detail/support/xxh64.hpp>
#include <dacoexec/detail/zstd/frame.hpp>
#include <dacoexec/detail/zstd/literals.hpp>
#include <dacoexec/detail/zstd/sequences.hpp>

namespace dacoexec::detail::zstd {
class input_stream
{
  using outcome = codec::step_result;
  enum class stage : std::uint8_t {
    signature,
    skip_length,
    skip,
    descriptor,
    fields,
    block_header,
    body,
    literals,
    sequence,
    emit,
    checksum
  };
  static constexpr std::size_t word = 4;
  static constexpr std::size_t max_header = 13;
  stage next_ = stage::signature;
  limits policy_{};
  frame frame_;
  std::span<std::byte> packed_;
  std::span<std::byte> scratch_;
  std::span<std::byte> ring_;
  lz::history history_;
  support::xxh64 hash_;
  std::uint64_t metadata_{};
  lz::header_bytes<max_header> header_;
  std::size_t needed_ = word;
  std::size_t skip_{};
  std::size_t stored_{};
  std::size_t loaded_{};
  std::size_t block_left_{};
  std::size_t regenerated_{};
  unsigned type_{};
  bool last_{};
  literal_section literals_;
  sequences sequences_;
  bytes plain_;
  command operation_;
  std::array<std::byte, codec::step_slice> batch_{};
  bytes pending_;

  auto expect(stage next, std::size_t count) noexcept -> status
  {
    next_ = next;
    needed_ = count;
    header_.filled_ = 0;
    return status::success();
  }

  auto reserve(decode_progress &progress) noexcept -> status
  {
    auto const size = operation_.literals_ + operation_.length_;
    if (size > block_left_) { return invalid(field::plain_size); }
    if (frame_.size_ && size > *frame_.size_ - (progress.reserved_bytes_ - frame_.start_)) {
      return status::fail({ errc::invalid_payload, field::plain_size, frame_.size_bit_ });
    }
    if (size > policy_.max_output_bytes_ - progress.reserved_bytes_) {
      return status::fail({ errc::output_limit_exceeded, field::output });
    }
    progress.reserved_bytes_ += size;
    block_left_ -= size;
    next_ = stage::emit;
    return status::success();
  }

  auto start_block(std::size_t flags, decode_progress &progress) noexcept -> status
  {
    if (progress.blocks_ >= policy_.max_blocks_) {
      return status::fail({ errc::capacity_exceeded, field::block_count });
    }
    last_ = (flags & 1U) != 0;
    type_ = static_cast<unsigned>((flags >> 1U) & 3U);
    if (type_ == 3) { return status::fail({ errc::invalid_payload, field::block_type, header_.position_ + 1 }); }
    regenerated_ = flags >> 3U;
    if (regenerated_ > frame_.limit_) {
      return status::fail({ errc::invalid_payload, field::payload_size, header_.position_ + 3 });
    }
    block_left_ = frame_.limit_;
    loaded_ = 0;
    stored_ = type_ == 1 ? 1 : regenerated_;
    if (stored_ > frame_.limit_) { return invalid(field::payload_size); }
    if (type_ != 2) {
      operation_ = { .literals_ = regenerated_ };
      auto const reserved = reserve(progress);
      if (!reserved.has_value()) { return reserved; }
    }
    next_ = stage::body;
    return status::success();
  }

  auto finish_frame(decode_progress &progress) noexcept -> status
  {
    if (frame_.checksum_ && progress.verified_bytes_ == frame_.start_) {
      progress.verified_bytes_ = progress.decoded_bytes_;
    }
    ++progress.frames_;
    return expect(stage::signature, word);
  }

  auto finish_block(decode_progress &progress) noexcept -> status
  {
    ++progress.blocks_;
    if (!last_) { return expect(stage::block_header, 3); }
    if (frame_.size_ && progress.decoded_bytes_ - frame_.start_ != *frame_.size_) {
      return status::fail({ errc::invalid_payload, field::plain_size, frame_.size_bit_ });
    }
    if (frame_.checksum_) { return expect(stage::checksum, word); }
    return finish_frame(progress);
  }

  auto parse(decode_progress &progress) noexcept -> status
  {
    auto const data = bytes(header_.bytes_).first(needed_);
    auto const start = header_.position_;
    switch (next_) {
    case stage::signature: {
      if (progress.frames_ >= policy_.max_frames_) {
        return status::fail({ errc::capacity_exceeded, field::frame_count });
      }
      auto const marker = little(data);
      constexpr std::uint32_t mask = 0xfffffff0U;
      if ((marker & mask) == skippable) { return expect(stage::skip_length, word); }
      if (marker != magic) { return status::fail({ errc::invalid_archive, field::signature, start }); }
      return expect(stage::descriptor, 1);
    }
    case stage::skip_length:
      skip_ = static_cast<std::uint32_t>(little(data));
      if (skip_ > policy_.max_metadata_bytes_ - metadata_) {
        return status::fail({ errc::capacity_exceeded, field::extra, start });
      }
      metadata_ += skip_;
      next_ = stage::skip;
      return status::success();
    case stage::descriptor:
      if ((first(data) & reserved_flag) != 0) {
        return status::fail({ errc::invalid_archive, field::reserved, start + 3 });
      }
      return expect(stage::fields, frame_.descriptor(first(data)));
    case stage::fields: {
      auto const parsed = frame_.parse(data, start, policy_, progress.decoded_bytes_);
      if (!parsed.has_value()) { return parsed; }
      history_.reset(ring_.first(frame_.window_));
      hash_ = {};
      literals_.tree_.depth_ = 0;
      sequences_.reset();
      return expect(stage::block_header, 3);
    }
    case stage::block_header:
      return start_block(static_cast<std::uint32_t>(little(data)), progress);
    case stage::checksum:
      if (little(data) != static_cast<std::uint32_t>(hash_.digest())) {
        return status::fail({ errc::checksum_mismatch, field::checksum, start });
      }
      return finish_frame(progress);
    default:
      return status::fail({ errc::invalid_state, field::session });
    }
  }

  auto receive(codec::step_io &pages) noexcept -> status
  {
    auto const capacity = policy_.max_input_bytes_ - pages.state_.progress_.input_bytes_;
    if (capacity == 0) { return status::fail({ errc::input_limit_exceeded, field::input }); }
    if (next_ == stage::skip || next_ == stage::body) {
      auto const remaining = next_ == stage::skip ? skip_ : stored_ - loaded_;
      auto const size = static_cast<std::uint32_t>(
        std::min<std::uint64_t>({ capacity, remaining, pages.input_.size(), codec::step_slice }));
      auto const source = pages.input_.first(size);
      auto const moved = pages.consume(size);
      if (!moved.has_value()) { return moved; }
      if (next_ == stage::skip) {
        skip_ -= size;
      } else {
        std::ranges::copy(source, packed_.subspan(loaded_).begin());
        loaded_ += size;
      }
      return status::success();
    }
    auto const needed = needed_ - header_.filled_;
    auto const count = static_cast<std::uint32_t>(std::min<std::uint64_t>(capacity, needed));
    auto const moved = header_.take(pages, header_.filled_ + count);
    if (!moved.has_value() || header_.filled_ != needed_) { return moved; }
    return parse(pages.state_.progress_);
  }

  auto start_body(std::uint64_t position) noexcept -> status
  {
    auto const body = packed_.first(stored_);
    if (type_ != 2) {
      plain_ = body;
      next_ = stage::emit;
      return status::success();
    }
    auto const base = position - (stored_ * octet);
    auto const ready = literals_.open(body, scratch_.first(frame_.limit_), base);
    if (!ready.has_value()) { return ready; }
    auto const section = literals_.section_;
    auto const loaded = sequences_.open(body.subspan(section), base + (section * octet));
    if (!loaded.has_value()) { return loaded; }
    plain_ = scratch_.first(literals_.size_);
    next_ = stage::literals;
    return status::success();
  }

  auto sequence(decode_progress &progress) noexcept -> status
  {
    if (sequences_.count_ == 0) {
      operation_ = { .literals_ = plain_.size() };
    } else {
      auto const decoded = sequences_.decode(operation_);
      if (!decoded.has_value()) { return decoded; }
      if (operation_.literals_ > plain_.size()) { return invalid(field::literal_length); }
      auto const distance = operation_.distance_;
      if (distance == 0 || distance > frame_.window_
          || (distance > operation_.literals_ && distance - operation_.literals_ > history_.available())) {
        return invalid(field::match_distance);
      }
    }
    return reserve(progress);
  }

  auto emit(decode_progress &progress) noexcept -> status
  {
    auto &literal = operation_.literals_;
    auto &match = operation_.length_;
    if (literal == 0 && match == 0) {
      if (type_ == 2 && (sequences_.count_ != 0 || !plain_.empty())) {
        next_ = stage::sequence;
        return status::success();
      }
      return finish_block(progress);
    }
    auto const part = std::span(batch_).first(std::min(literal != 0 ? literal : match, batch_.size()));
    if (literal != 0) {
      if (type_ == 1) {
        std::ranges::fill(part, plain_.front());
      } else {
        std::ranges::copy(plain_.first(part.size()), part.begin());
        plain_ = plain_.subspan(part.size());
      }
      for (auto value : part) { history_.push(value); }
      literal -= part.size();
    } else {
      auto const copied = history_.copy(operation_.distance_, part);
      if (!copied.has_value()) { return copied; }
      match -= part.size();
    }
    if (frame_.checksum_) { hash_.update(part); }
    progress.decoded_bytes_ += part.size();
    pending_ = part;
    return status::success();
  }

public:
  using limits_type = limits;

  [[nodiscard]] static constexpr auto workspace_size(limits const &options = {}) noexcept -> std::size_t
  {
    auto const window = options.max_window_bytes_;
    auto const pages = 2 * std::min(window, max_block);
    if (window > std::numeric_limits<std::size_t>::max() - pages) { return 0; }
    return window + pages;
  }

  auto start(limits const &options, std::span<std::byte> workspace) noexcept -> status
  {
    auto const size = workspace_size(options);
    if (size == 0 && options.max_window_bytes_ != 0) {
      return status::fail({ errc::numeric_overflow, field::workspace });
    }
    if (workspace.size() < size) { return status::fail({ errc::capacity_exceeded, field::workspace }); }
    policy_ = options;
    auto const page = std::min(options.max_window_bytes_, max_block);
    packed_ = workspace.first(page);
    scratch_ = workspace.subspan(page, page);
    ring_ = workspace.subspan(2 * page, options.max_window_bytes_);
    return status::success();
  }

  auto advance(codec::step_io &pages) noexcept -> outcome
  {
    auto &progress = pages.state_.progress_;
    if (!pending_.empty()) {
      if (pages.output_.empty()) { return outcome::success(step_status::need_output); }
      auto const sent = pages.drain(pending_);
      if (auto const *error = sent.error_if()) { return outcome::fail(*error); }
      pending_ = pending_.subspan(*sent.value_if());
      return outcome::success(step_status::yielded);
    }
    if (next_ == stage::skip && skip_ == 0) {
      ++progress.frames_;
      return lz::transition(expect(stage::signature, word));
    }
    if (next_ == stage::body && loaded_ == stored_) { return lz::transition(start_body(progress.bit_offset_)); }
    if (next_ == stage::literals) {
      if (!literals_.done()) { return lz::transition(literals_.advance()); }
      next_ = stage::sequence;
    }
    if (next_ == stage::sequence) { return lz::transition(sequence(progress)); }
    if (next_ == stage::emit) { return lz::transition(emit(progress)); }
    if (pages.input_.empty()) {
      if (next_ == stage::signature && header_.filled_ == 0 && progress.frames_ != 0 && pages.state_.final_) {
        return outcome::success(step_status::done);
      }
      return pages.missing(errc::truncated_input, field::input);
    }
    return lz::transition(receive(pages));
  }
};
}// namespace dacoexec::detail::zstd

namespace dacoexec::zstd {
inline constexpr unsigned decoder_revision = 1;
using limits = detail::zstd::limits;
using decoder = detail::codec::step_decoder<detail::zstd::input_stream>;
}// namespace dacoexec::zstd
#endif
