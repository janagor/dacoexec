//! Single-profile native archives without a separate metadata table.
#ifndef DACOEXEC_CODEC_NATIVE_DECODER_HPP
#define DACOEXEC_CODEC_NATIVE_DECODER_HPP
#include <cstddef>
#include <cstdint>
#include <dacoexec/detail/codec/frame_decoder.hpp>
#include <dacoexec/detail/codec/input_frame.hpp>
#include <dacoexec/detail/codec/native_fields.hpp>
#include <limits>

namespace dacoexec::detail::codec {
struct native_limits
{
  std::size_t max_frame_size_ = native_max_frame;
  std::uint64_t max_output_bytes_ = std::numeric_limits<std::uint64_t>::max();
};

template<class Payload, native_signature signature>
using native_decoder = frame_decoder<input_frame<Payload>, signature, native_limits>;
}// namespace dacoexec::detail::codec
#endif
