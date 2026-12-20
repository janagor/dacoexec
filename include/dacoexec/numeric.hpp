//! \file
//! Reversible numeric transforms. Every call starts a new block.
#ifndef DACOEXEC_NUMERIC_HPP
#define DACOEXEC_NUMERIC_HPP

#include <cstddef>
#include <dacoexec/detail/numeric/predict.hpp>
#include <span>
#include <type_traits>
#include <vector>

namespace dacoexec::numeric {
//! Keep the first word and subtract each preceding word modulo 2^width.
template<detail::numeric::word Word, std::size_t extent>
[[nodiscard]] auto differences(std::span<Word, extent> input) -> std::vector<std::remove_const_t<Word>>
{ return detail::numeric::encode<detail::numeric::predictor::first>(input); }

//! Recover unsigned 8/16/32/64-bit words from first differences.
template<detail::numeric::word Word, std::size_t extent>
[[nodiscard]] auto inverse_differences(std::span<Word, extent> input) -> std::vector<std::remove_const_t<Word>>
{ return detail::numeric::decode<detail::numeric::predictor::first>(input); }

//! Keep the first word and first difference, then emit differences of successive differences.
template<detail::numeric::word Word, std::size_t extent>
[[nodiscard]] auto second_differences(std::span<Word, extent> input) -> std::vector<std::remove_const_t<Word>>
{ return detail::numeric::encode<detail::numeric::predictor::second>(input); }

//! Recover the first differences, then the original words.
template<detail::numeric::word Word, std::size_t extent>
[[nodiscard]] auto inverse_second_differences(std::span<Word, extent> input) -> std::vector<std::remove_const_t<Word>>
{ return detail::numeric::decode<detail::numeric::predictor::second>(input); }

//! Keep the first word and XOR each subsequent word with its original predecessor.
template<detail::numeric::word Word, std::size_t extent>
[[nodiscard]] auto xor_previous(std::span<Word, extent> input) -> std::vector<std::remove_const_t<Word>>
{ return detail::numeric::encode<detail::numeric::predictor::exclusive_or>(input); }

//! Restore words by cumulative XOR.
template<detail::numeric::word Word, std::size_t extent>
[[nodiscard]] auto inverse_xor_previous(std::span<Word, extent> input) -> std::vector<std::remove_const_t<Word>>
{ return detail::numeric::decode<detail::numeric::predictor::exclusive_or>(input); }
}// namespace dacoexec::numeric
#endif// DACOEXEC_NUMERIC_HPP
