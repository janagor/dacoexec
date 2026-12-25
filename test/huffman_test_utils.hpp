#include <dacoexec/detail/huffman/types.hpp>
#ifndef DACOEXEC_TEST_HUFFMAN_TEST_UTILS_HPP
#define DACOEXEC_TEST_HUFFMAN_TEST_UTILS_HPP

#include <dacoexec/detail/huffman/canonical.hpp>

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

// The public index type covers exactly the codebook's complete byte alphabet.
[[nodiscard]] constexpr auto canonical_word(dacoexec::detail::huffman::canonical_codebook const &book,
  std::uint8_t symbol) -> dacoexec::detail::huffman::codeword
{ return book.at(symbol); }

}// namespace test_detail

#endif// DACOEXEC_TEST_HUFFMAN_TEST_UTILS_HPP
