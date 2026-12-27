//! DHF1 encoding in bounded ordered batches.
#ifndef DACOEXEC_HUFFMAN_PARALLEL_ENCODER_HPP
#define DACOEXEC_HUFFMAN_PARALLEL_ENCODER_HPP
#include <dacoexec/detail/codec/checked_encode_source.hpp>
#include <dacoexec/detail/codec/native_signatures.hpp>
#include <dacoexec/detail/huffman/payload.hpp>

namespace dacoexec::detail::huffman {
template<class View, class Sink, class Options>
using checked_source = codec::checked_encode_source<View, Sink, packed_candidate, signature, Options>;
using prepare_worker = codec::prepare_frame<packed_candidate>;
}// namespace dacoexec::detail::huffman
#endif
