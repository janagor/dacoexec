//! DLW1 code packing with zero-filled trailing bits.
#ifndef DACOEXEC_LZW_PACK_HPP
#define DACOEXEC_LZW_PACK_HPP
#include <cstddef>
#include <cstdint>
#include <dacoexec/detail/codec/native_candidate.hpp>
#include <dacoexec/detail/codec/packed_output.hpp>
#include <dacoexec/detail/lzw/dictionary.hpp>
#include <dacoexec/detail/lzw/limits.hpp>
#include <span>

namespace dacoexec::detail::lzw {
inline auto pack(std::span<std::byte const> input, std::span<std::byte> destination) -> std::size_t
{
  codec::packed_output writer{ .storage_ = destination };
  bool complete = true;
  parse(input, [&](std::uint16_t code) -> void {
    if (complete) { complete = writer.field<code_width>(code); }
  });
  return complete ? writer.written_ : 0;
}

using candidate = codec::native_candidate<pack>;
}// namespace dacoexec::detail::lzw
#endif
