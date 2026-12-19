//! DBR1 stores an independent primary row and packet stream per compressed frame.
#ifndef DACOEXEC_BWT_RLE_ARCHIVE_FORMAT_HPP
#define DACOEXEC_BWT_RLE_ARCHIVE_FORMAT_HPP

#include <array>
#include <dacoexec/detail/bwt_rle/payload.hpp>
#include <dacoexec/detail/codec/native_archive.hpp>

namespace dacoexec::detail::bwt_rle {
using stream_format = codec::native_archive<std::array{ 'D', 'B', 'R', '1' }, encode_payload, decode_payload>;
}// namespace dacoexec::detail::bwt_rle

#endif// DACOEXEC_BWT_RLE_ARCHIVE_FORMAT_HPP
