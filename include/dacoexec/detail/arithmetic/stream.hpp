//! Incremental archive compression.
#ifndef DACOEXEC_ARITHMETIC_STREAM_HPP
#define DACOEXEC_ARITHMETIC_STREAM_HPP
#include <dacoexec/detail/arithmetic/archive_format.hpp>
#include <dacoexec/detail/codec/stream.hpp>

namespace dacoexec::detail::arithmetic {
//! Incremental archive writer. Exceptions propagate; prior sink writes remain.
template<std::ranges::viewable_range R, io::byte_output_sink S>
  requires byte_input_range<std::views::all_t<R>>
[[nodiscard]] auto compress_stream(R &&source, S &sink, stream_options options = {}) -> stream_statistics
{ return codec::compress_stream<stream_format>(std::forward<R>(source), sink, options); }

}// namespace dacoexec::detail::arithmetic
#endif// DACOEXEC_ARITHMETIC_STREAM_HPP
