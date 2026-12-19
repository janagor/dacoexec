//! DLW1 starts with a literal dictionary in each compressed frame.
#ifndef DACOEXEC_LZW_ARCHIVE_FORMAT_HPP
#define DACOEXEC_LZW_ARCHIVE_FORMAT_HPP
#include <array>
#include <dacoexec/detail/codec/native_archive.hpp>
#include <dacoexec/detail/lzw/codes.hpp>

namespace dacoexec::detail::lzw {
using stream_format = codec::native_archive<std::array{ 'D', 'L', 'W', '1' }, encode_codes, decode_codes>;
}// namespace dacoexec::detail::lzw
#endif// DACOEXEC_LZW_ARCHIVE_FORMAT_HPP
