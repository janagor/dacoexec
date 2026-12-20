//! DSS1 stores an independent token stream in each compressed frame.
#ifndef DACOEXEC_LZSS_ARCHIVE_FORMAT_HPP
#define DACOEXEC_LZSS_ARCHIVE_FORMAT_HPP
#include <array>
#include <dacoexec/detail/codec/native_archive.hpp>
#include <dacoexec/detail/lzss/tokens.hpp>

namespace dacoexec::detail::lzss {
using stream_format = codec::native_archive<std::array{ 'D', 'S', 'S', '1' }, encode_tokens, decode_tokens>;
}// namespace dacoexec::detail::lzss
#endif// DACOEXEC_LZSS_ARCHIVE_FORMAT_HPP
