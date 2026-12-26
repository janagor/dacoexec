//! \file
//! Arithmetic block support.

#ifndef DACOEXEC_ARITHMETIC_BLOCK_HPP
#define DACOEXEC_ARITHMETIC_BLOCK_HPP

#include <dacoexec/detail/arithmetic/encoder.hpp>
#include <utility>

namespace dacoexec::detail::arithmetic {

[[nodiscard]] inline auto compress_block(byte_block block) -> encoded_block
{ return encoder{}.encode(std::move(block)); }

}// namespace dacoexec::detail::arithmetic
#endif// DACOEXEC_ARITHMETIC_BLOCK_HPP
