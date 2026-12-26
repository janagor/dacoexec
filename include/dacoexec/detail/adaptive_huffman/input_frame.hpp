//! One MSB-first byte per transition. NYT introductions can cross calls.
#ifndef DACOEXEC_ADAPTIVE_HUFFMAN_INPUT_FRAME_HPP
#define DACOEXEC_ADAPTIVE_HUFFMAN_INPUT_FRAME_HPP
#include <array>
#include <cstddef>
#include <dacoexec/detail/adaptive_huffman/symbol_reader.hpp>
#include <dacoexec/detail/codec/count.hpp>
#include <dacoexec/detail/codec/input_frame.hpp>
#include <dacoexec/detail/codec/native_decoder.hpp>
#include <dacoexec/detail/codec/native_fields.hpp>
#include <dacoexec/detail/codec/step.hpp>
#include <dacoexec/detail/support/byte.hpp>
#include <dacoexec/errc.hpp>
#include <dacoexec/result.hpp>
#include <span>

namespace dacoexec::detail::adaptive_huffman {
struct packed_body
{
  // Preserve member initialization when the frame's optional constructs
  // this payload. Avoid a redundant clear of the adaptive tree.
  // NOLINTNEXTLINE(hicpp-use-equals-default,modernize-use-equals-default)
  packed_body() noexcept {}

  symbol_reader reader_{};

  [[nodiscard]] static auto missing_field() noexcept -> field { return field::body; }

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
        auto const start = position;
        position = end;
        if (left == support::bits_per_byte || (bits & ((1U << left) - 1U)) != 0) {
          return result<void>::fail({ errc::invalid_payload, field::padding, start });
        }
        break;
      }
      auto const symbol = reader_.next(((bits >> (left - 1U)) & 1U) != 0, position++);
      if (auto const *error = symbol.error_if()) { return result<void>::fail(*error); }
      if (symbol.value_if()->complete_) { scratch.subspan(frame.produced_++).front() = symbol.value_if()->value_; }
    }
    if (frame.left_ == 0 && frame.produced_ < scratch.size()) {
      return result<void>::fail({ errc::invalid_payload, field::body, position });
    }
    return result<void>::success();
  }
};

inline constexpr auto signature = codec::native_magic<std::array{ 'D', 'A', 'H', '1' }>;
using input_decoder = codec::native_decoder<packed_body, signature>;
}// namespace dacoexec::detail::adaptive_huffman
#endif
