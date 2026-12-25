//! Emit canonical words MSB first into an exactly sized candidate body.
#ifndef DACOEXEC_HUFFMAN_PACK_HPP
#define DACOEXEC_HUFFMAN_PACK_HPP

#include <cstddef>
#include <cstdint>
#include <dacoexec/detail/huffman/canonical_impl.hpp>
#include <dacoexec/detail/huffman/types.hpp>
#include <dacoexec/detail/support/byte.hpp>
#include <dacoexec/errc.hpp>
#include <dacoexec/result.hpp>
#include <span>

namespace dacoexec::detail::huffman {
constexpr auto pack_words(std::span<std::byte const> plain,
  canonical_words const &words,
  std::span<std::byte> packed) noexcept -> result<void>
{
  constexpr auto width = support::bits_per_byte;
  std::uint64_t pending = 0;
  unsigned count = 0;
  for (auto value : plain) {
    auto const word = words.at(std::to_integer<unsigned char>(value));
    if (word.length_ == 0 || word.length_ > max_canonical_bits
        || static_cast<std::uint64_t>(word.bits_) >= (std::uint64_t{ 1 } << word.length_)) {
      return result<void>::fail({ errc::invalid_argument, field::literal_tree });
    }
    // At most seven buffered low bits plus a 32-bit word are live.
    pending = (pending << word.length_) | word.bits_;
    count += word.length_;
    while (count >= width) {
      if (packed.empty()) { return result<void>::fail({ errc::capacity_exceeded, field::workspace }); }
      count -= width;
      packed.front() = static_cast<std::byte>(pending >> count);
      packed = packed.subspan(1);
    }
  }
  if (count != 0) {
    if (packed.empty()) { return result<void>::fail({ errc::capacity_exceeded, field::workspace }); }
    packed.front() = static_cast<std::byte>(pending << (width - count));
    packed = packed.subspan(1);
  }
  if (!packed.empty()) { return result<void>::fail({ errc::invalid_argument, field::payload_size }); }
  return result<void>::success();
}
}// namespace dacoexec::detail::huffman
#endif
