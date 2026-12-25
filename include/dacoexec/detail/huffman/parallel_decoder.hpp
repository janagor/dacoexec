//! Optional ordered batch decoding with typed codec failures.
#ifndef DACOEXEC_HUFFMAN_PARALLEL_DECODER_HPP
#define DACOEXEC_HUFFMAN_PARALLEL_DECODER_HPP
#include <cstddef>
#include <dacoexec/detail/codec/checked_parallel.hpp>
#include <dacoexec/detail/codec/native_fields.hpp>
#include <dacoexec/detail/huffman/input_frame.hpp>
#include <dacoexec/detail/model/alphabet.hpp>

namespace dacoexec::detail::huffman {
struct batch_format
{
  using limits_type = input_limits;
  static constexpr auto signature = huffman::signature;
  static constexpr bool alternate = false;

  static constexpr auto metadata_size(codec::native_kind kind) noexcept -> std::size_t
  { return kind == codec::native_kind::compressed ? model::alphabet_size : 0U; }
};
template<class View, class Sink> using batch_source = codec::checked_decode_source<View, Sink, batch_format>;
using batch_worker = codec::verify_body<input_frame>;
}// namespace dacoexec::detail::huffman
#endif
