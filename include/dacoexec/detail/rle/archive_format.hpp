//! DRL1 stores an independent packet stream in each compressed frame.
#ifndef DACOEXEC_RLE_ARCHIVE_FORMAT_HPP
#define DACOEXEC_RLE_ARCHIVE_FORMAT_HPP
#include <array>
#include <dacoexec/detail/codec/native_archive.hpp>
#include <dacoexec/detail/rle/packets.hpp>

namespace dacoexec::detail::rle {
using stream_format = codec::native_archive<std::array{ 'D', 'R', 'L', '1' }, encode_packets, decode_packets>;
}// namespace dacoexec::detail::rle
#endif// DACOEXEC_RLE_ARCHIVE_FORMAT_HPP
