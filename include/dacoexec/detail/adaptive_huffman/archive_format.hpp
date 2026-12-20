//! DAH1 starts a fresh FGK tree for each compressed frame.
#ifndef DACOEXEC_ADAPTIVE_HUFFMAN_ARCHIVE_FORMAT_HPP
#define DACOEXEC_ADAPTIVE_HUFFMAN_ARCHIVE_FORMAT_HPP
#include <array>
#include <dacoexec/detail/adaptive_huffman/payload.hpp>
#include <dacoexec/detail/codec/native_archive.hpp>

namespace dacoexec::detail::adaptive_huffman {
using stream_format = codec::native_archive<std::array{ 'D', 'A', 'H', '1' }, encode_payload, decode_payload>;
}// namespace dacoexec::detail::adaptive_huffman
#endif// DACOEXEC_ADAPTIVE_HUFFMAN_ARCHIVE_FORMAT_HPP
