//! DPC1 uses tags 01 and 02 for complete frame-local range streams.
#ifndef DACOEXEC_PPM3_ARCHIVE_FORMAT_HPP
#define DACOEXEC_PPM3_ARCHIVE_FORMAT_HPP

#include <array>
#include <dacoexec/detail/arithmetic/range/model_payload.hpp>
#include <dacoexec/detail/codec/native_archive.hpp>
#include <dacoexec/detail/ppm3/model.hpp>

namespace dacoexec::detail::ppm3 {
using stream_format = codec::native_archive<std::array{ 'D', 'P', 'C', '1' },
  arithmetic::encode_model<probabilities<ppm::method::c>>,
  arithmetic::decode_model<probabilities<ppm::method::c>>,
  arithmetic::encode_model<probabilities<ppm::method::d>>,
  arithmetic::decode_model<probabilities<ppm::method::d>>>;
}// namespace dacoexec::detail::ppm3

#endif// DACOEXEC_PPM3_ARCHIVE_FORMAT_HPP
