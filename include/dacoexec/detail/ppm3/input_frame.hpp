//! DPC1 extends DPP1's exclusion state with a bounded order-three row.
#ifndef DACOEXEC_PPM3_INPUT_FRAME_HPP
#define DACOEXEC_PPM3_INPUT_FRAME_HPP
#include <array>
#include <dacoexec/detail/arithmetic/range/input_frame.hpp>
#include <dacoexec/detail/codec/frame_decoder.hpp>
#include <dacoexec/detail/codec/input_frame.hpp>
#include <dacoexec/detail/codec/native_decoder.hpp>
#include <dacoexec/detail/codec/native_fields.hpp>
#include <dacoexec/detail/ppm/input_frame.hpp>
#include <dacoexec/detail/ppm3/triples.hpp>

namespace dacoexec::detail::ppm3 {
using packed_body = arithmetic::range_body<ppm::suffix_model<triples>>;
inline constexpr auto signature = codec::native_magic<std::array{ 'D', 'P', 'C', '1' }>;
using input_decoder =
  codec::frame_decoder<codec::input_frame<packed_body>, signature, codec::native_limits, codec::two_profiles>;
}// namespace dacoexec::detail::ppm3
#endif
