//! D781 phrase pairs and optional terminal prefix.
#ifndef DACOEXEC_LZ78_PAIRS_HPP
#define DACOEXEC_LZ78_PAIRS_HPP

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <dacoexec/detail/lz78/dictionary.hpp>
#include <dacoexec/detail/support/endian.hpp>
#include <dacoexec/error.hpp>
#include <span>
#include <vector>

namespace dacoexec::detail::lz78 {
inline constexpr auto index_width = sizeof(std::uint16_t);
inline constexpr auto pair_width = index_width + 1;

[[nodiscard]] inline auto encode_pairs(std::span<std::byte const> input) -> std::vector<std::byte>
{
  std::vector<std::byte> output;
  // Each emitted pair or final index consumes at least one source byte.
  if (input.size() > output.max_size() / pair_width) {
    throw exception(errc::numeric_overflow, "LZ78 candidate too large");
  }
  output.reserve(input.size() * pair_width);
  auto const write_index = [&](std::uint16_t index) -> void {
    for (auto value : support::write_u16_le(index)) { output.push_back(value); }
  };
  auto const tail = parse(input, [&](std::uint16_t parent, std::byte suffix) -> void {
    write_index(parent);
    output.push_back(suffix);
  });
  if (tail != 0) { write_index(tail); }
  return output;
}

struct phrase
{
  std::uint16_t parent_{};
  std::uint16_t length_{};
  std::byte suffix_{};
};

[[nodiscard]] inline auto decode_pairs(std::span<std::byte const> input, std::size_t size) -> std::vector<std::byte>
{
  if (input.size() % pair_width == 1) { throw exception(errc::invalid_payload, "Short LZ78 index"); }
  std::vector<std::byte> output;
  output.reserve(size);
  dictionary children;
  std::vector<phrase> phrases;
  // Index 65535 is never referenced because inserting it resets the dictionary.
  auto const capacity = std::min<std::size_t>(input.size() / pair_width, last_index - 1);
  phrases.reserve(capacity + 1);
  phrases.emplace_back();
  std::vector<std::byte> scratch;
  scratch.reserve(capacity);
  while (!input.empty()) {
    auto const parent = support::read_u16_le(input.first<index_width>());
    input = input.subspan(index_width);
    bool const terminal = input.empty();
    if (parent >= phrases.size() || (terminal && parent == 0)) {
      throw exception(errc::invalid_payload, "Invalid LZ78 prefix");
    }
    // A phrase is at most as long as its index. Check the entire expansion before copying.
    auto const length = static_cast<std::size_t>(phrases.at(parent).length_) + static_cast<std::size_t>(!terminal);
    if (length > size - output.size()) { throw exception(errc::invalid_payload, "LZ78 phrase exceeds frame"); }
    scratch.clear();
    for (auto index = parent; index != 0; index = phrases.at(index).parent_) {
      scratch.push_back(phrases.at(index).suffix_);
    }
    output.insert(output.end(), scratch.rbegin(), scratch.rend());
    if (terminal) { break; }

    auto const suffix = input.front();
    input = input.subspan(1);
    if (children.extend(parent, suffix) != 0) { throw exception(errc::invalid_payload, "Duplicate LZ78 phrase"); }
    output.push_back(suffix);
    if (children.empty()) {
      phrases.resize(1);
    } else {
      phrases.push_back({ .parent_ = parent, .length_ = static_cast<std::uint16_t>(length), .suffix_ = suffix });
    }
  }
  if (output.size() != size) { throw exception(errc::invalid_payload, "Short LZ78 output"); }
  return output;
}
}// namespace dacoexec::detail::lz78
#endif// DACOEXEC_LZ78_PAIRS_HPP
