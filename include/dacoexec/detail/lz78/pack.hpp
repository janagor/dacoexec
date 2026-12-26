//! Greedy D781 phrases with a bounded candidate and optional terminal prefix.
#ifndef DACOEXEC_LZ78_PACK_HPP
#define DACOEXEC_LZ78_PACK_HPP
#include <cstddef>
#include <cstdint>
#include <dacoexec/detail/codec/native_candidate.hpp>
#include <dacoexec/detail/lz78/dictionary.hpp>
#include <dacoexec/detail/support/endian.hpp>
#include <span>

namespace dacoexec::detail::lz78 {
inline auto pack(std::span<std::byte const> input, std::span<std::byte> destination) -> std::size_t
{
  std::size_t written = 0;
  auto const index = [&](std::uint16_t prefix) -> void {
    for (auto value : support::write_u16_le(prefix)) { destination.subspan(written++).front() = value; }
  };
  bool exhausted = false;
  auto const terminal = parse(input, [&](std::uint16_t parent, std::byte suffix) -> void {
    if (destination.size() - written < sizeof(parent) + 1) {
      exhausted = true;
      return;
    }
    index(parent);
    destination.subspan(written++).front() = suffix;
  });
  if (exhausted) { return 0; }
  if (terminal != 0) {
    if (destination.size() - written < sizeof(terminal)) { return 0; }
    index(terminal);
  }
  return written;
}

using candidate = codec::native_candidate<pack>;
}// namespace dacoexec::detail::lz78
#endif
