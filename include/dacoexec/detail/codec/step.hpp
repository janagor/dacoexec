//! Per-call spans and persistent protocol state for incremental decoders.
#ifndef DACOEXEC_CODEC_STEP_HPP
#define DACOEXEC_CODEC_STEP_HPP
#include <algorithm>
#include <cstddef>
#include <dacoexec/decoder.hpp>
#include <dacoexec/detail/codec/count.hpp>
#include <span>

namespace dacoexec::detail::codec {
using step_result = result<step_status>;
inline constexpr std::size_t step_slice = 4096;

struct session
{
  decode_progress progress_{};
  bool active_ = false;
  bool final_ = false;
  std::size_t final_bytes_ = 0;

  constexpr void reset() noexcept { *this = session{ .active_ = true }; }

  constexpr void clear_call() noexcept
  {
    progress_.consumed_ = 0;
    progress_.written_ = 0;
  }

  constexpr auto begin(std::size_t input_size, bool final, work_quota work) noexcept -> result<void>
  {
    clear_call();
    if (!active_) { return result<void>::fail({ errc::invalid_state, field::session }); }
    if (work == 0) {
      active_ = false;
      return result<void>::fail({ errc::invalid_argument, field::work });
    }
    if (final_ && (!final || input_size != final_bytes_)) {
      active_ = false;
      return result<void>::fail({ errc::invalid_argument, field::input });
    }
    final_ = final;
    final_bytes_ = input_size;
    return result<void>::success();
  }

  constexpr auto finish(step_result outcome) noexcept -> step_result
  {
    if (auto const *status = outcome.value_if()) {
      progress_.complete_ = *status == step_status::done;
      active_ = !progress_.complete_ && *status != step_status::cancelled;
    } else {
      active_ = false;
    }
    return outcome;
  }

  constexpr auto cancel() noexcept -> step_result
  {
    clear_call();
    if (!active_) { return step_result::fail({ errc::invalid_state, field::session }); }
    return finish(step_result::success(step_status::cancelled));
  }
};

// Never stored in a decoder. All subspans expire at the end of one step.
struct step_io
{
  // This temporary cannot be rebound and exists for one call only.
  session &state_;// NOLINT(cppcoreguidelines-avoid-const-or-ref-data-members)
  std::span<std::byte const> input_;
  std::span<std::byte> output_;

  // The caller has already checked count against input_.size(). Pass false
  // when fetching bytes into a bit reader whose logical cursor lags behind.
  constexpr auto consume(std::size_t count, bool interpret = true) noexcept -> result<void>
  {
    auto &progress = state_.progress_;
    auto next = progress.input_bytes_;
    auto const taken = advance_count(next, count, field::input);
    if (!taken.has_value()) { return taken; }
    if (interpret) {
      auto const moved = advance_bytes_as_bits(progress.bit_offset_, count);
      if (!moved.has_value()) { return moved; }
    }
    progress.input_bytes_ = next;
    progress.consumed_ += count;
    state_.final_bytes_ -= count;
    input_ = input_.subspan(count);
    return result<void>::success();
  }

  [[nodiscard]] constexpr auto missing(errc code, field operation) const noexcept -> step_result
  {
    if (!state_.final_) { return step_result::success(step_status::need_input); }
    return step_result::fail({ code, operation, state_.progress_.bit_offset_ });
  }

  // The full output operation was reserved before expansion. Only account
  // for bytes actually transferred into the caller's span.
  constexpr auto drain(std::span<std::byte const> pending) noexcept -> result<std::size_t>
  {
    auto const count = std::min({ step_slice, pending.size(), output_.size() });
    auto &progress = state_.progress_;
    auto const moved = advance_count(progress.delivered_bytes_, count, field::output);
    if (auto const *error = moved.error_if()) { return result<std::size_t>::fail(*error); }
    std::ranges::copy(pending.first(count), output_.begin());
    output_ = output_.subspan(count);
    progress.written_ += count;
    return result<std::size_t>::success(count);
  }
};
}// namespace dacoexec::detail::codec
#endif
