#ifndef DACOEXEC_PACKING_FRAME_HPP
#define DACOEXEC_PACKING_FRAME_HPP
#include <algorithm>
#include <bit>
#include <cstddef>
#include <cstdint>
#include <dacoexec/detail/packing/fixed.hpp>
#include <dacoexec/error.hpp>
#include <dacoexec/result.hpp>
#include <limits>
#include <span>
#include <vector>

namespace dacoexec::detail::packing {
inline constexpr std::size_t block_words = 128;
inline constexpr std::size_t header_size = sizeof(std::uint64_t) + 1;

[[nodiscard]] constexpr auto header_bytes(std::size_t count) noexcept -> std::size_t
{ return ((count / block_words) + (count % block_words != 0 ? 1U : 0U)) * header_size; }

[[nodiscard]] inline auto encode_frames(words input) -> std::vector<std::byte>
{
  std::vector<std::byte> output;
  auto const headers = header_bytes(input.size());
  if (input.size_bytes() > output.max_size() - headers) { throw exception(errc::numeric_overflow); }
  output.reserve(input.size_bytes() + headers);
  while (!input.empty()) {
    auto const block = input.first(std::min(block_words, input.size()));
    auto const [low, high] = std::ranges::minmax_element(block);
    auto const width = static_cast<std::uint8_t>(std::bit_width(*high - *low));
    append_word(output, *low);
    output.push_back(static_cast<std::byte>(width));
    append_fields(output, width, block, *low);
    input = input.subspan(block.size());
  }
  return output;
}

[[nodiscard]] inline auto read_frames(bytes input, std::span<std::uint64_t> output) noexcept -> result<void>
{
  auto const end = input.size();
  auto const truncated = result<void>::fail({ errc::truncated_input, field::body, bit_index(end) });
  if (end < header_bytes(output.size())) { return truncated; }
  while (!output.empty()) {
    auto const start = end - input.size();
    if (input.size() < header_size) { return truncated; }
    auto const base = read_word(input);
    auto const width = std::to_integer<std::uint8_t>(input.first(header_size).back());
    auto const width_start = bit_index(start + sizeof(base));
    if (width > word_bits) { return result<void>::fail({ errc::invalid_payload, field::code_length, width_start }); }
    input = input.subspan(header_size);
    auto const block = output.first(std::min(block_words, output.size()));
    auto const extent = packed_size(block.size(), width);
    if (input.size() < extent) { return truncated; }
    auto const payload = read_block(input.first(extent), block, width, start + header_size);
    if (!payload.has_value()) { return payload; }
    auto const [low, high] = std::ranges::minmax_element(block);
    if (*high > std::numeric_limits<std::uint64_t>::max() - base) {
      return result<void>::fail({ errc::numeric_overflow, field::body, bit_index(start) });
    }
    if (*low != 0) { return result<void>::fail({ errc::invalid_payload, field::body, bit_index(start) }); }
    if (std::bit_width(*high) != width) {
      return result<void>::fail({ errc::invalid_payload, field::code_length, width_start });
    }
    for (auto &value : block) { value += base; }
    output = output.subspan(block.size());
    input = input.subspan(extent);
  }
  if (!input.empty()) {
    return result<void>::fail({ errc::invalid_payload, field::end_of_stream, bit_index(end - input.size()) });
  }
  return result<void>::success();
}

[[nodiscard]] inline auto write_frames(words input, std::span<std::byte> output) noexcept -> result<std::size_t>
{
  auto const capacity = output.size();
  while (!input.empty()) {
    if (output.size() < header_size) { return result<std::size_t>::fail({ errc::capacity_exceeded, field::output }); }
    auto const block = input.first(std::min(block_words, input.size()));
    auto const [low, high] = std::ranges::minmax_element(block);
    auto const width = static_cast<std::uint8_t>(std::bit_width(*high - *low));
    write_word(output, *low);
    output.first(header_size).back() = static_cast<std::byte>(width);
    output = output.subspan(header_size);
    auto const written = write_block(block, width, output, *low);
    if (!written.has_value()) { return written; }
    output = output.subspan(*written.value_if());
    input = input.subspan(block.size());
  }
  return result<std::size_t>::success(capacity - output.size());
}
}// namespace dacoexec::detail::packing
#endif
