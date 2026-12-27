//! Checked snappy frames and externally bounded raw blocks.
#ifndef DACOEXEC_SNAPPY_ENCODER_HPP
#define DACOEXEC_SNAPPY_ENCODER_HPP
#include <cstddef>
#include <cstdint>
#include <dacoexec/detail/lz/block_size.hpp>
#include <dacoexec/detail/lz/encode_block.hpp>
#include <dacoexec/detail/snappy/block.hpp>
#include <dacoexec/detail/snappy/output_stream.hpp>
#include <dacoexec/encoder.hpp>// IWYU pragma: export
#include <dacoexec/result.hpp>
#include <limits>
#include <stop_token>

namespace dacoexec::snappy {
struct block_encode_options
{
  std::uint64_t max_input_bytes_ = default_block_size;
  std::uint64_t max_output_bytes_ = std::numeric_limits<std::uint64_t>::max();
};

struct encode_options
{
  std::size_t block_size_ = detail::snappy::chunk_limit;
  std::uint64_t max_input_bytes_ = std::numeric_limits<std::uint64_t>::max();
  std::uint64_t max_output_bytes_ = std::numeric_limits<std::uint64_t>::max();
};

//! Encode one raw block through EOF.
template<encode_source Source, encode_sink Sink>
[[nodiscard]] auto
  // NOLINTNEXTLINE(cppcoreguidelines-missing-std-forward) Borrow even temporary callbacks as lvalues.
  encode_block(Source &&source, Sink &&sink, block_encode_options options = {}, std::stop_token const &stop = {})
    -> result<encode_statistics>
{ return detail::lz::encode_block(source, sink, options, stop, detail::snappy::pack, detail::snappy::max_plain_size); }

//! Emit one framed stream. Only encode_status::complete certifies the result.
template<encode_source Source, encode_sink Sink>
// NOLINTNEXTLINE(cppcoreguidelines-missing-std-forward) Borrow even temporary callbacks as lvalues.
[[nodiscard]] auto encode(Source &&source, Sink &&sink, encode_options options = {}, std::stop_token const &stop = {})
  -> result<encode_statistics>
{ return detail::snappy::write_frame(source, sink, options, stop); }
}// namespace dacoexec::snappy
#endif
