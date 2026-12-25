//! Native encoder codewords built from the checked canonical tables.
#ifndef DACOEXEC_DEFLATE_HUFFMAN_HPP
#define DACOEXEC_DEFLATE_HUFFMAN_HPP
#include <array>
#include <dacoexec/detail/deflate/bits.hpp>
#include <dacoexec/detail/deflate/codes.hpp>
#include <dacoexec/detail/deflate/decode_table.hpp>
#include <dacoexec/errc.hpp>
#include <dacoexec/result.hpp>
#include <span>

namespace dacoexec::detail::deflate {
class huffman_tree
{
  decode_table table_{};
  std::array<codeword, literal_count> words_{};

public:
  constexpr auto build(alphabet kind, std::span<unsigned const> widths) noexcept -> result<void>
  {
    words_.fill({});
    return table_.build(kind, widths, words_);
  }

  [[nodiscard]] constexpr auto code(unsigned symbol) const noexcept -> result<codeword>
  {
    if (!table_.accepts(symbol) || std::span(words_).subspan(symbol).front().width_ == 0) {
      return result<codeword>::fail({ errc::invalid_payload, field::literal_length });
    }
    return result<codeword>::success(std::span(words_).subspan(symbol).front());
  }

  [[nodiscard]] constexpr auto table() const noexcept -> decode_table const & { return table_; }
};

template<alphabet kind, auto const &widths> consteval auto fixed_tree() -> huffman_tree
{
  static_assert([]() constexpr -> bool {
    huffman_tree tree;
    return tree.build(kind, widths).has_value();
  }());
  huffman_tree tree;
  static_cast<void>(tree.build(kind, widths));
  return tree;
}

inline constexpr auto fixed_literals = fixed_tree<alphabet::literal_length, literal_widths>();
inline constexpr auto fixed_distances = fixed_tree<alphabet::distance, distance_widths>();
}// namespace dacoexec::detail::deflate
#endif
