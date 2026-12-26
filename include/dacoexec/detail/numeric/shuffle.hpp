//! Transpositions for byte sequences with caller-supplied element boundaries.
#ifndef DACOEXEC_NUMERIC_SHUFFLE_HPP
#define DACOEXEC_NUMERIC_SHUFFLE_HPP

#include <algorithm>
#include <cstddef>
#include <dacoexec/detail/numeric/block.hpp>
#include <dacoexec/error.hpp>
#include <dacoexec/result.hpp>
#include <span>
#include <vector>

namespace dacoexec::detail::numeric {
[[nodiscard]] constexpr auto layout(std::size_t count, std::size_t width, std::size_t capacity) noexcept -> result<void>
{
  if (!valid_width(width) || count % width != 0) {
    return result<void>::fail({ errc::invalid_argument, field::limits });
  }
  if (capacity < count) { return result<void>::fail({ errc::capacity_exceeded, field::output }); }
  return result<void>::success();
}

inline auto check_layout(std::size_t size, std::size_t width) -> void
{
  if (!valid_width(width) || size % width != 0) {
    throw exception(errc::invalid_argument, "Expected whole elements of 1, 2, 4 or 8 bytes");
  }
  check_count<std::byte>(size);
}

template<bool inverse>
[[nodiscard]] auto
  byte_planes(std::span<std::byte const> input, std::size_t width, std::span<std::byte> output) noexcept -> result<void>
{
  auto const checked = layout(input.size(), width, output.size());
  if (!checked.has_value()) { return checked; }
  auto const count = input.size() / width;
  std::size_t plane = 0;
  for (std::size_t position = 0; position < width; ++position) {
    for (std::size_t element = 0; element < count; ++element) {
      auto const offset = (element * width) + position;
      if constexpr (inverse) {
        output.subspan(offset).front() = input.subspan(plane).front();
      } else {
        output.subspan(plane).front() = input.subspan(offset).front();
      }
      ++plane;
    }
  }
  return checked;
}

template<bool inverse>
[[nodiscard]] auto byte_planes(std::span<std::byte const> input, std::size_t width) -> std::vector<std::byte>
{
  check_layout(input.size(), width);
  std::vector<std::byte> output(input.size());
  static_cast<void>(byte_planes<inverse>(input, width, output));
  return output;
}

inline constexpr std::size_t lanes = 8;

// Gather one bit from each of eight bytes. The inverse transposes the same matrix with unit source stride.
[[nodiscard]] inline auto gather(std::span<std::byte const> input, std::size_t stride, std::size_t bit) -> std::byte
{
  unsigned result = 0;
  for (std::size_t lane = 0; lane < lanes; ++lane) {
    result |= ((std::to_integer<unsigned>(input.subspan(lane * stride).front()) >> bit) & 1U) << lane;
  }
  return static_cast<std::byte>(result);
}

template<bool inverse>
[[nodiscard]] auto bit_planes(std::span<std::byte const> input, std::size_t width, std::span<std::byte> output) noexcept
  -> result<void>
{
  auto const checked = layout(input.size(), width, output.size());
  if (!checked.has_value()) { return checked; }
  auto const group_size = lanes * width;
  std::size_t base = 0;
  for (; input.size() - base >= group_size; base += group_size) {
    for (std::size_t position = 0; position < width; ++position) {
      auto const column = base + position;
      auto const planes = base + (position * lanes);
      for (std::size_t i = 0; i < lanes; ++i) {
        if constexpr (inverse) {
          output.subspan(column + (i * width)).front() = gather(input.subspan(planes), 1, i);
        } else {
          output.subspan(planes + i).front() = gather(input.subspan(column), width, i);
        }
      }
    }
  }
  std::ranges::copy(input.subspan(base), std::span(output).subspan(base).begin());
  return checked;
}

template<bool inverse>
[[nodiscard]] auto bit_planes(std::span<std::byte const> input, std::size_t width) -> std::vector<std::byte>
{
  check_layout(input.size(), width);
  std::vector<std::byte> output(input.size());
  static_cast<void>(bit_planes<inverse>(input, width, output));
  return output;
}

}// namespace dacoexec::detail::numeric
#endif// DACOEXEC_NUMERIC_SHUFFLE_HPP
