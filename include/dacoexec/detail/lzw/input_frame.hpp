//! Fixed-width MSB-first DLW1 codes with a possible final zero nibble.
#ifndef DACOEXEC_LZW_INPUT_FRAME_HPP
#define DACOEXEC_LZW_INPUT_FRAME_HPP
#include <array>
#include <cstddef>
#include <cstdint>
#include <dacoexec/detail/codec/count.hpp>
#include <dacoexec/detail/codec/input_frame.hpp>
#include <dacoexec/detail/codec/native_decoder.hpp>
#include <dacoexec/detail/codec/native_fields.hpp>
#include <dacoexec/detail/codec/step.hpp>
#include <dacoexec/detail/lzw/input_dictionary.hpp>
#include <dacoexec/detail/lzw/limits.hpp>
#include <dacoexec/detail/support/byte.hpp>
#include <dacoexec/errc.hpp>
#include <dacoexec/result.hpp>
#include <span>

namespace dacoexec::detail::lzw {
struct packed_body
{
  // The frame's optional value-initializes this object. A user-provided
  // constructor lets the dictionary initialize only its live entries.
  // NOLINTNEXTLINE(hicpp-use-equals-default,modernize-use-equals-default)
  packed_body() noexcept {}

  input_dictionary dictionary_;
  unsigned code_ = 0;
  unsigned filled_ = 0;

  [[nodiscard]] static auto missing_field() noexcept -> field { return field::dictionary; }

  auto expand(codec::input_frame<packed_body> &frame, codec::step_io &pages, std::span<std::byte> scratch) noexcept
    -> result<void>
  {
    auto &position = pages.state_.progress_.bit_offset_;
    auto end = position;
    auto const checked = codec::advance_bytes_as_bits(end, 1);
    if (!checked.has_value()) { return checked; }
    auto const bits = std::to_integer<unsigned>(pages.input_.front());
    auto const moved = pages.consume(1, false);
    if (!moved.has_value()) { return moved; }
    --frame.left_;
    for (unsigned left = support::bits_per_byte; left != 0; --left) {
      if (frame.produced_ == scratch.size()) {
        constexpr auto padding = code_width - support::bits_per_byte;
        auto const start = position;
        position = end;
        if (left != padding || (bits & ((1U << padding) - 1U)) != 0) {
          return result<void>::fail({ errc::invalid_payload, field::padding, start });
        }
        break;
      }
      code_ = (code_ << 1U) | ((bits >> (left - 1U)) & 1U);
      ++position;
      if (++filled_ == code_width) {
        auto const expanded = dictionary_.expand(code_, scratch, frame.produced_, position - code_width);
        if (!expanded.has_value()) { return expanded; }
        code_ = 0;
        filled_ = 0;
      }
    }
    if (frame.left_ == 0 && frame.produced_ != scratch.size()) {
      return result<void>::fail({ errc::invalid_payload, field::dictionary, position });
    }
    return result<void>::success();
  }
};

inline constexpr auto signature = codec::native_magic<std::array{ 'D', 'L', 'W', '1' }>;
using input_decoder = codec::native_decoder<packed_body, signature>;
}// namespace dacoexec::detail::lzw
#endif
