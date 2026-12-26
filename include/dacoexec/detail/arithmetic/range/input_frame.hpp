//! One range initialization byte, normalization byte or model interval per work unit.
#ifndef DACOEXEC_ARITHMETIC_RANGE_INPUT_FRAME_HPP
#define DACOEXEC_ARITHMETIC_RANGE_INPUT_FRAME_HPP
#include <cstddef>
#include <cstdint>
#include <dacoexec/detail/arithmetic/range/code.hpp>
#include <dacoexec/detail/codec/input_frame.hpp>
#include <dacoexec/detail/codec/step.hpp>
#include <dacoexec/result.hpp>
#include <optional>
#include <span>

namespace dacoexec::detail::arithmetic {
// A PPM escape advances the model without producing a byte.
using interval_result = result<std::optional<std::uint8_t>>;

template<class Model> struct range_body
{
  range_code code_{};
  Model model_{};
  bool finished_ = false;

  [[nodiscard]] static constexpr auto extra_size(std::size_t limit) noexcept -> std::size_t
  { return Model::bytes(limit); }

  [[nodiscard]] static constexpr auto missing_field() noexcept -> field { return field::body; }

  [[nodiscard]] auto pending() const noexcept -> bool { return !finished_ && !code_.needs_byte(); }

  auto expand(codec::input_frame<range_body> &frame,
    codec::step_io &pages,
    // NOLINTNEXTLINE(bugprone-easily-swappable-parameters) Shared frame driver supplies plaintext then workspace.
    std::span<std::byte> plain,
    std::span<std::byte> workspace) noexcept -> result<void>
  {
    // The code and interval describe the body as a whole. Only a missing
    // or surplus byte has a location at the current input cursor.
    if (code_.needs_byte()) {
      auto const value = pages.input_.front();
      auto const moved = pages.consume(1);
      if (!moved.has_value()) { return moved; }
      --frame.left_;
      auto const accepted = code_.feed(value, frame.body_start_);
      if (!accepted.has_value()) { return accepted; }
    } else {
      auto const symbol = model_.decode(code_, frame.header_, workspace, frame.body_start_);
      if (auto const *error = symbol.error_if()) { return result<void>::fail(*error); }
      if (auto byte = *symbol.value_if()) { plain.subspan(frame.produced_++).front() = static_cast<std::byte>(*byte); }
    }
    if (code_.needs_byte() && frame.left_ == 0) {
      return result<void>::fail({ errc::invalid_payload, field::body, pages.state_.progress_.bit_offset_ });
    }
    if (!code_.needs_byte() && frame.produced_ == plain.size()) {
      finished_ = true;
      return code_.finish(frame.left_, { frame.left_ == 0 ? frame.body_start_ : pages.state_.progress_.bit_offset_ });
    }
    return result<void>::success();
  }
};
}// namespace dacoexec::detail::arithmetic
#endif
