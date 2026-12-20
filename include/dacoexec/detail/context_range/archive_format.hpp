//! DCR1 uses tags 01 and 02 for complete frame-local range streams.
#ifndef DACOEXEC_CONTEXT_RANGE_ARCHIVE_FORMAT_HPP
#define DACOEXEC_CONTEXT_RANGE_ARCHIVE_FORMAT_HPP

#include <array>
#include <dacoexec/detail/arithmetic/range/model_payload.hpp>
#include <dacoexec/detail/codec/native_archive.hpp>
#include <dacoexec/detail/context_range/model.hpp>

namespace dacoexec::detail::context_range {
using stream_format = codec::native_archive<std::array{ 'D', 'C', 'R', '1' },
  arithmetic::encode_model<probabilities<1>>,
  arithmetic::decode_model<probabilities<1>>,
  arithmetic::encode_model<probabilities<2>>,
  arithmetic::decode_model<probabilities<2>>>;
}// namespace dacoexec::detail::context_range

#endif// DACOEXEC_CONTEXT_RANGE_ARCHIVE_FORMAT_HPP
