//! D771 stores an independent token stream in each compressed frame.
#ifndef DACOEXEC_LZ77_ARCHIVE_FORMAT_HPP
#define DACOEXEC_LZ77_ARCHIVE_FORMAT_HPP
#include <array>
#include <dacoexec/detail/codec/native_archive.hpp>
#include <dacoexec/detail/lz77/tokens.hpp>

namespace dacoexec::detail::lz77 {
using stream_format = codec::native_archive<std::array{ 'D', '7', '7', '1' }, encode_tokens, decode_tokens>;
}// namespace dacoexec::detail::lz77
#endif// DACOEXEC_LZ77_ARCHIVE_FORMAT_HPP
