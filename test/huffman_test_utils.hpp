#include <dacoexec/detail/huffman/types.hpp>
#ifndef DACOEXEC_TEST_HUFFMAN_TEST_UTILS_HPP
#define DACOEXEC_TEST_HUFFMAN_TEST_UTILS_HPP

#include <dacoexec/detail/huffman/canonical_impl.hpp>

#include <cstdint>

#include <dacoexec/detail/huffman/tree.hpp>
#include <dacoexec/detail/model/alphabet.hpp>
#include <stdexcept>

namespace test_detail {
template<typename... Storage>
constexpr auto valid_lengths(dacoexec::detail::model::frequency_table const &frequencies, Storage &...storage)
  -> dacoexec::detail::huffman::code_length_table
{
  dacoexec::detail::huffman::code_length_table lengths{};
  if (!dacoexec::detail::huffman::build_code_lengths(frequencies, lengths, storage...).has_value()) {
    throw std::logic_error("Expected a valid Huffman tree");
  }
  return lengths;
}

constexpr auto valid_words(dacoexec::detail::huffman::code_length_table const &lengths)
  -> dacoexec::detail::huffman::canonical_words
{
  dacoexec::detail::huffman::canonical_words words{};
  if (!dacoexec::detail::huffman::checked_words(lengths, words, 0).has_value()) {
    throw std::logic_error("Expected valid canonical widths");
  }
  return words;
}

constexpr auto accepted(dacoexec::detail::huffman::code_length_table const &lengths) -> bool
{
  dacoexec::detail::huffman::canonical_words words{};
  return dacoexec::detail::huffman::checked_words(lengths, words, 0).has_value();
}

[[nodiscard]] constexpr auto canonical_word(dacoexec::detail::huffman::canonical_words const &book, std::uint8_t symbol)
  -> dacoexec::detail::huffman::codeword
{ return book.at(symbol); }

}// namespace test_detail

#endif// DACOEXEC_TEST_HUFFMAN_TEST_UTILS_HPP
