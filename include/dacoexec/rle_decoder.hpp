//! DRL1 decoding with a caller-owned plaintext frame.
#ifndef DACOEXEC_RLE_DECODER_HPP
#define DACOEXEC_RLE_DECODER_HPP
#include <array>
#include <cstddef>
#include <cstdint>
#include <dacoexec/detail/codec/frame_decoder.hpp>
#include <dacoexec/detail/codec/native_fields.hpp>
#include <dacoexec/detail/rle/frame.hpp>
#include <limits>

namespace dacoexec::rle {
inline constexpr unsigned decoder_revision = 1;

struct limits
{
  std::size_t max_frame_size_ = detail::codec::native_max_frame;
  std::uint64_t max_output_bytes_ = std::numeric_limits<std::uint64_t>::max();
};

//! One single-owner decoder. See docs/rle.md for the span and lifetime contract.
using decoder = detail::codec::
  frame_decoder<detail::rle::frame, detail::codec::native_magic<std::array{ 'D', 'R', 'L', '1' }>, limits>;
}// namespace dacoexec::rle
#endif
