#ifndef DACOEXEC_PACKING_SIMPLE8B_HPP
#define DACOEXEC_PACKING_SIMPLE8B_HPP
#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <dacoexec/detail/packing/fixed.hpp>
#include <dacoexec/error.hpp>
#include <dacoexec/result.hpp>
#include <span>
#include <vector>

namespace dacoexec::detail::packing {
struct group
{
  std::size_t count_;
  std::size_t width_;
};

inline constexpr std::size_t payload_bits = 60;
inline constexpr std::array<group, 16> selectors{ { { .count_ = 240, .width_ = 0 },
  { .count_ = 120, .width_ = 0 },
  { .count_ = 60, .width_ = 1 },
  { .count_ = 30, .width_ = 2 },
  { .count_ = 20, .width_ = 3 },
  { .count_ = 15, .width_ = 4 },
  { .count_ = 12, .width_ = 5 },
  { .count_ = 10, .width_ = 6 },
  { .count_ = 8, .width_ = 7 },
  { .count_ = 7, .width_ = 8 },
  { .count_ = 6, .width_ = 10 },
  { .count_ = 5, .width_ = 12 },
  { .count_ = 4, .width_ = 15 },
  { .count_ = 3, .width_ = 20 },
  { .count_ = 2, .width_ = 30 },
  { .count_ = 1, .width_ = 60 } } };

[[nodiscard]] inline auto fits(words input, group layout) noexcept -> bool
{
  if (input.size() < layout.count_) { return false; }
  return std::ranges::all_of(input.first(layout.count_), [layout](std::uint64_t value) noexcept -> bool {
    return layout.width_ == 0 ? value == 1 : (value >> layout.width_) == 0;
  });
}

// Keep word selection separate from the little-endian wire representation.
[[nodiscard]] inline auto next_word(words &input) -> std::uint64_t
{
  std::uint64_t selector = 0;
  for (auto layout : selectors) {
    if (fits(input, layout)) {
      auto word = selector << payload_bits;
      if (layout.width_ != 0) {
        std::size_t shift = 0;
        for (auto value : input.first(layout.count_)) {
          word |= value << shift;
          shift += layout.width_;
        }
      }
      input = input.subspan(layout.count_);
      return word;
    }
    ++selector;
  }
  throw exception(errc::invalid_argument, "Simple-8b requires values below 2^60");
}

[[nodiscard]] inline auto encode_simple8b(words input) -> std::vector<std::byte>
{
  std::vector<std::byte> output;
  output.reserve(input.size_bytes());
  while (!input.empty()) { append_word(output, next_word(input)); }
  return output;
}

[[nodiscard]] inline auto decode_simple8b(bytes input, std::size_t count) -> std::vector<std::uint64_t>
{
  if (input.size() % sizeof(std::uint64_t) != 0) { throw exception(errc::truncated_input); }
  auto const extent = input.size() / sizeof(std::uint64_t);
  if (extent > count) { throw exception(errc::invalid_payload); }
  if (count != 0 && extent <= (count - 1) / selectors.front().count_) { throw exception(errc::truncated_input); }
  std::vector<std::uint64_t> output;
  output.reserve(count);
  while (!input.empty()) {
    auto const word = take_word(input);
    auto const layout = selectors.at(static_cast<std::uint8_t>(word >> payload_bits));
    if (layout.count_ > count - output.size()) { throw exception(errc::invalid_payload, "Excess Simple-8b values"); }
    auto payload = word & ((std::uint64_t{ 1 } << payload_bits) - 1);
    auto const mask = (std::uint64_t{ 1 } << layout.width_) - 1;
    for (std::size_t i = 0; i < layout.count_; ++i) {
      output.push_back(layout.width_ == 0 ? 1 : payload & mask);
      payload >>= layout.width_;
    }
    if (payload != 0) { throw exception(errc::invalid_payload, "Nonzero Simple-8b padding"); }
  }
  if (output.size() != count) { throw exception(errc::truncated_input); }
  return output;
}

[[nodiscard]] inline auto read_groups(bytes input, std::span<std::uint64_t> output) noexcept -> result<void>
{
  auto const end = input.size();
  auto const truncated = result<void>::fail({ errc::truncated_input, field::body, bit_index(end) });
  if (end % sizeof(std::uint64_t) != 0) { return truncated; }
  auto const extent = end / sizeof(std::uint64_t);
  if (extent > output.size()) {
    return result<void>::fail(
      { errc::invalid_payload, field::end_of_stream, bit_index(output.size() * sizeof(std::uint64_t)) });
  }
  if (!output.empty() && extent <= (output.size() - 1) / selectors.front().count_) { return truncated; }
  while (!input.empty()) {
    auto const start = bit_index(end - input.size());
    auto const word = read_word(input);
    auto const layout = std::span(selectors).subspan(static_cast<std::uint8_t>(word >> payload_bits)).front();
    if (layout.count_ > output.size()) {
      return result<void>::fail({ errc::invalid_payload, field::selector, start + payload_bits });
    }
    auto payload = word & ((std::uint64_t{ 1 } << payload_bits) - 1);
    auto const mask = (std::uint64_t{ 1 } << layout.width_) - 1;
    for (auto &value : output.first(layout.count_)) {
      value = layout.width_ == 0 ? 1 : payload & mask;
      payload >>= layout.width_;
    }
    if (payload != 0) {
      return result<void>::fail({ errc::invalid_payload, field::padding, start + (layout.count_ * layout.width_) });
    }
    output = output.subspan(layout.count_);
    input = input.subspan(sizeof(word));
  }
  if (!output.empty()) { return truncated; }
  return result<void>::success();
}
}// namespace dacoexec::detail::packing
#endif
