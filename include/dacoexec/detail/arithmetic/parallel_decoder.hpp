//! Checked DAC1 batch acquisition and verification.
#ifndef DACOEXEC_ARITHMETIC_PARALLEL_DECODER_HPP
#define DACOEXEC_ARITHMETIC_PARALLEL_DECODER_HPP
#include <dacoexec/detail/arithmetic/input_frame.hpp>
#include <dacoexec/detail/codec/checked_parallel.hpp>
#include <dacoexec/detail/model/parallel_decoder.hpp>

namespace dacoexec::detail::arithmetic {
using batch_format = model::entropy_batch<input_frame, signature, minima, layout>;
template<class View, class Sink> using batch_source = codec::checked_decode_source<View, Sink, batch_format>;
using batch_worker = codec::verify_body<batch_format>;
}// namespace dacoexec::detail::arithmetic
#endif
