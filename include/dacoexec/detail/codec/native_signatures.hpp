//! Magic bytes shared by the native frame readers and writers.
#ifndef DACOEXEC_DETAIL_CODEC_NATIVE_SIGNATURES_HPP
#define DACOEXEC_DETAIL_CODEC_NATIVE_SIGNATURES_HPP
#include <array>
#include <dacoexec/detail/codec/native_fields.hpp>

namespace dacoexec::detail::adaptive_huffman {
inline constexpr auto signature = codec::native_magic<std::array{ 'D', 'A', 'H', '1' }>;
}// namespace dacoexec::detail::adaptive_huffman

namespace dacoexec::detail::ans {
inline constexpr auto signature = codec::native_magic<std::array{ 'D', 'A', 'N', '1' }>;
}// namespace dacoexec::detail::ans

namespace dacoexec::detail::arithmetic {
inline constexpr auto signature = codec::native_magic<std::array{ 'D', 'A', 'C', '1' }>;
}// namespace dacoexec::detail::arithmetic

namespace dacoexec::detail::bwt_rle {
inline constexpr auto signature = codec::native_magic<std::array{ 'D', 'B', 'R', '1' }>;
}// namespace dacoexec::detail::bwt_rle

namespace dacoexec::detail::context_range {
inline constexpr auto signature = codec::native_magic<std::array{ 'D', 'C', 'R', '1' }>;
}// namespace dacoexec::detail::context_range

namespace dacoexec::detail::fse {
inline constexpr auto signature = codec::native_magic<std::array{ 'D', 'F', 'E', '1' }>;
}// namespace dacoexec::detail::fse

namespace dacoexec::detail::huffman {
inline constexpr auto signature = codec::native_magic<std::array{ 'D', 'H', 'F', '1' }>;
}// namespace dacoexec::detail::huffman

namespace dacoexec::detail::lz77 {
inline constexpr auto signature = codec::native_magic<std::array{ 'D', '7', '7', '1' }>;
}// namespace dacoexec::detail::lz77

namespace dacoexec::detail::lz78 {
inline constexpr auto signature = codec::native_magic<std::array{ 'D', '7', '8', '1' }>;
}// namespace dacoexec::detail::lz78

namespace dacoexec::detail::lzss {
inline constexpr auto signature = codec::native_magic<std::array{ 'D', 'S', 'S', '1' }>;
}// namespace dacoexec::detail::lzss

namespace dacoexec::detail::lzw {
inline constexpr auto signature = codec::native_magic<std::array{ 'D', 'L', 'W', '1' }>;
}// namespace dacoexec::detail::lzw

namespace dacoexec::detail::ppm {
inline constexpr auto signature = codec::native_magic<std::array{ 'D', 'P', 'P', '1' }>;
}// namespace dacoexec::detail::ppm

namespace dacoexec::detail::ppm3 {
inline constexpr auto signature = codec::native_magic<std::array{ 'D', 'P', 'C', '1' }>;
}// namespace dacoexec::detail::ppm3

namespace dacoexec::detail::rle {
inline constexpr auto signature = codec::native_magic<std::array{ 'D', 'R', 'L', '1' }>;
}// namespace dacoexec::detail::rle
#endif
