//! D781 starts with an empty phrase dictionary in each compressed frame.
#ifndef DACOEXEC_LZ78_ARCHIVE_FORMAT_HPP
#define DACOEXEC_LZ78_ARCHIVE_FORMAT_HPP
#include <array>
#include <dacoexec/detail/codec/native_archive.hpp>
#include <dacoexec/detail/lz78/pairs.hpp>

namespace dacoexec::detail::lz78 {
using stream_format = codec::native_archive<std::array{ 'D', '7', '8', '1' }, encode_pairs, decode_pairs>;
}// namespace dacoexec::detail::lz78
#endif// DACOEXEC_LZ78_ARCHIVE_FORMAT_HPP
