//! Raw liblzf-compatible control stream without a file header.
#ifndef DACOEXEC_LZF_BLOCK_HPP
#define DACOEXEC_LZF_BLOCK_HPP
#include <cstddef>
#include <dacoexec/detail/lz77/matcher.hpp>
#include <dacoexec/detail/lzf/format.hpp>
#include <dacoexec/result.hpp>
#include <span>
#include <vector>

namespace dacoexec::detail::lzf {
[[nodiscard]] inline auto pack(std::span<std::byte const> input, std::vector<std::byte> &output) -> result<void>
{
  output.clear();
  // A match saves at least one byte, paying for a possible extra literal run.
  auto const overhead = (input.size() / literal_limit) + static_cast<std::size_t>(input.size() % literal_limit != 0);
  if (input.size() > output.max_size() - overhead) {
    return result<void>::fail({ errc::numeric_overflow, field::payload_size });
  }
  output.reserve(input.size() + overhead);
  std::size_t literals = 0;
  lz77::bounded_matcher<window, longest>(input, {}).parse([&](lz77::token const &next) -> void {
    if (next.distance_ == 0) {
      if (literals == 0) { output.emplace_back(); }
      output.at(output.size() - 1 - literals) = static_cast<std::byte>(literals);
      output.push_back(next.literal_);
      literals = (literals + 1) % literal_limit;
      return;
    }
    literals = 0;
    auto const offset = next.distance_ - 1;
    auto const length = next.length_ - 2;
    auto const field = length < extended ? length : extended;
    output.push_back(static_cast<std::byte>((field << length_shift) | (offset >> low_bits)));
    if (length >= extended) { output.push_back(static_cast<std::byte>(length - extended)); }
    output.push_back(static_cast<std::byte>(offset & ((1U << low_bits) - 1)));
  });
  return result<void>::success();
}

}// namespace dacoexec::detail::lzf
#endif
