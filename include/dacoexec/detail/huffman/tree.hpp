#include <dacoexec/result.hpp>
//! \file
//! Deterministic, allocation-free Huffman code-length construction.

#ifndef DACOEXEC_HUFFMAN_TREE_HPP
#define DACOEXEC_HUFFMAN_TREE_HPP

#include <dacoexec/detail/adt/huffman_tree.hpp>
#include <dacoexec/detail/huffman/tree_builder.hpp>
#include <dacoexec/detail/huffman/types.hpp>
#include <dacoexec/detail/model/alphabet.hpp>

namespace dacoexec::detail::huffman {

/**
 * Build one deterministic Huffman length for every byte value.
 *
 * Equal frequencies are ordered by the smallest symbol in the subtree, then
 * by the earlier node. The result does not depend on pointer values,
 * allocation, or the order in which the table was filled. The same table
 * produces the same lengths on every supported compiler.
 *
 * An empty table yields all zeros. One present symbol receives length 1, so
 * zero stays reserved for absent symbols. Two present symbols both receive
 * length 1. A parent frequency that would pass the maximum std::uint64_t
 * returns numeric_overflow. On failure the destination remains unchanged.
 * The default static storage holds 511 nodes, enough for all byte symbols.
 * A caller may provide smaller or dynamic storage. Previously created
 * nodes stay alive on failure, and allocator exceptions propagate.
 */
template<class NodeStorage>
[[nodiscard]] constexpr auto build_code_lengths(model::frequency_table const &frequencies,
  code_length_table &output,
  NodeStorage &storage) -> result<void>
{ return length_builder<NodeStorage>{ storage }.build(frequencies, output); }

[[nodiscard]] constexpr auto build_code_lengths(model::frequency_table const &frequencies,
  code_length_table &output) noexcept -> result<void>
{
  adt::static_huffman_tree_arena storage;
  return build_code_lengths(frequencies, output, storage);
}
}// namespace dacoexec::detail::huffman
#endif
