//! DFE1 stages the bounded body because the marker and states are at its end.
#ifndef DACOEXEC_FSE_INPUT_FRAME_HPP
#define DACOEXEC_FSE_INPUT_FRAME_HPP
#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <dacoexec/detail/codec/count.hpp>
#include <dacoexec/detail/codec/input_frame.hpp>
#include <dacoexec/detail/codec/native_decoder.hpp>
#include <dacoexec/detail/codec/native_fields.hpp>
#include <dacoexec/detail/codec/step.hpp>
#include <dacoexec/detail/fse/count_reader.hpp>
#include <dacoexec/detail/fse/reverse.hpp>
#include <dacoexec/detail/fse/table.hpp>
#include <dacoexec/result.hpp>
#include <span>

namespace dacoexec::detail::fse {
struct packed_body
{
  enum class stage : std::uint8_t { copy, initialize, decode, complete };
  stage next_ = stage::copy;
  transitions table_{};
  reverse_stream stream_{};
  std::size_t prefix_ = 0;
  std::array<unsigned, lanes> states_{};
  std::array<std::uint64_t, lanes> positions_{};

  [[nodiscard]] static constexpr auto extra_size(std::size_t limit) noexcept -> std::size_t { return limit; }

  [[nodiscard]] static constexpr auto missing_field() noexcept -> field { return field::body; }

  [[nodiscard]] auto pending() const noexcept -> bool { return next_ == stage::initialize || next_ == stage::decode; }

  auto initialize(std::span<std::byte const> body, std::uint64_t &position) noexcept -> result<void>
  {
    auto const start = position;
    distribution freq;
    auto const header = parse_counts(body, freq, position);
    if (auto const *error = header.error_if()) { return result<void>::fail(*error); }
    prefix_ = *header.value_if();
    auto const bytes = body.subspan(prefix_);
    auto const opened = stream_.open(bytes, position);
    if (!opened.has_value()) { return opened; }
    for (std::size_t lane = 0; lane < lanes; ++lane) {
      auto const state = stream_.pop(bytes, freq.log_, position);
      if (auto const *error = state.error_if()) { return result<void>::fail(*error); }
      states_.at(lane) = *state.value_if();
      positions_.at(lane) = stream_.offset();
    }
    next_ = stage::decode;
    return table_.build(freq, start);
  }

  auto expand(codec::input_frame<packed_body> &frame,
    codec::step_io &pages,
    // NOLINTNEXTLINE(bugprone-easily-swappable-parameters) Shared frame driver supplies plaintext then workspace.
    std::span<std::byte> plain,
    std::span<std::byte> workspace) noexcept -> result<void>
  {
    auto const body = workspace.first(frame.header_.payload_size_);
    auto &position = pages.state_.progress_.bit_offset_;
    if (next_ == stage::copy) {
      if (plain.size() <= lanes) {
        return result<void>::fail({ errc::invalid_payload, field::body, frame.body_start_ });
      }
      // Validate the entire logical position range before prefetching.
      auto end = frame.body_start_;
      auto const checked = codec::advance_bytes_as_bits(end, body.size());
      if (!checked.has_value()) { return checked; }
      auto const count = std::min({ frame.left_, pages.input_.size(), codec::step_slice });
      auto const bytes = pages.input_.first(count);
      auto const moved = pages.consume(count, false);
      if (!moved.has_value()) { return moved; }
      std::ranges::copy(bytes, body.last(frame.left_).begin());
      frame.left_ -= count;
      if (frame.left_ == 0) { next_ = stage::initialize; }
      return result<void>::success();
    }
    if (next_ == stage::initialize) { return initialize(body, position); }

    auto const lane = frame.produced_ % lanes;
    auto &state = states_.at(lane);
    auto const row = table_.rows_.at(state);
    if (plain.size() - frame.produced_ <= lanes) {
      if (!row.initial_) {
        return result<void>::fail({ errc::invalid_payload, field::entropy_state, positions_.at(lane) });
      }
    } else {
      auto const suffix = stream_.pop(body.subspan(prefix_), row.bits_, position);
      if (auto const *error = suffix.error_if()) { return result<void>::fail(*error); }
      state = row.base_ + *suffix.value_if();
      if (row.bits_ != 0) { positions_.at(lane) = stream_.offset(); }
    }
    plain.subspan(frame.produced_++).front() = row.symbol_;
    if (frame.produced_ == plain.size()) {
      next_ = stage::complete;
      return stream_.finish();
    }
    return result<void>::success();
  }
};

inline constexpr auto signature = codec::native_magic<std::array{ 'D', 'F', 'E', '1' }>;
using input_decoder = codec::native_decoder<packed_body, signature>;
}// namespace dacoexec::detail::fse
#endif
