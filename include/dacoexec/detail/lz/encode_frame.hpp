//! Map the common loop's completed input units to blocks of one containing stream.
#ifndef DACOEXEC_DETAIL_LZ_ENCODE_FRAME_HPP
#define DACOEXEC_DETAIL_LZ_ENCODE_FRAME_HPP
#include <cstddef>
#include <dacoexec/detail/codec/encode_io.hpp>
#include <dacoexec/encoder.hpp>
#include <stop_token>

namespace dacoexec::detail::lz {
template<encode_source Source, encode_sink Sink>
auto encode_frame(Source &source,
  Sink &sink,
  auto options,
  std::stop_token const &stop,
  std::size_t maximum,
  auto factory) -> codec::encode_result
{
  auto const result = codec::encode_stream(source, sink, options, stop, { .maximum_ = maximum }, factory);
  if (!result.has_value()) { return result; }
  auto statistics = *result.value_if();
  statistics.blocks_ = statistics.frames_;
  statistics.frames_ = statistics.status_ == encode_status::complete ? 1U : 0U;
  return codec::encode_result::success(statistics);
}
}// namespace dacoexec::detail::lz
#endif
