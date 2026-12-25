//! Native encoder codewords built from the checked canonical tables.
#ifndef DACOEXEC_DEFLATE_HUFFMAN_HPP
#define DACOEXEC_DEFLATE_HUFFMAN_HPP
#include <array>
#include <dacoexec/detail/deflate/bits.hpp>
#include <dacoexec/detail/deflate/codes.hpp>
#include <dacoexec/detail/deflate/decode_table.hpp>
#include <dacoexec/error.hpp>
#include <span>

namespace dacoexec::detail::deflate {
class huffman_tree
{
  decode_table table_{};
  std::array<codeword, literal_count> words_{};

public:
  constexpr huffman_tree(alphabet kind, std::span<unsigned const> widths)
  {
    if (!table_.build(kind, widths, words_).has_value()) {
      throw exception(errc::invalid_payload, "Invalid DEFLATE tree");
    }
  }

  [[nodiscard]] constexpr auto code(unsigned symbol) const -> codeword
  {
    if (!table_.accepts(symbol) || words_.at(symbol).width_ == 0) {
      throw exception(errc::invalid_payload, "Invalid DEFLATE symbol");
    }
    return words_.at(symbol);
  }

  [[nodiscard]] constexpr auto table() const noexcept -> decode_table const & { return table_; }
};

inline constexpr huffman_tree fixed_literals{ alphabet::literal_length, literal_widths };
inline constexpr huffman_tree fixed_distances{ alphabet::distance, distance_widths };
}// namespace dacoexec::detail::deflate
#endif
