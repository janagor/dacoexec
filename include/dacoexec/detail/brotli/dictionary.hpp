//! RFC 7932 sections 7 and 8. The window and the static words have different distance domains.
#ifndef DACOEXEC_DETAIL_BROTLI_DICTIONARY_HPP
#define DACOEXEC_DETAIL_BROTLI_DICTIONARY_HPP
#include <dacoexec/detail/brotli/data.hpp>
#include <dacoexec/detail/brotli/wire.hpp>
#include <dacoexec/detail/lz/history.hpp>

namespace dacoexec::detail::brotli {
// NOLINTBEGIN(cppcoreguidelines-avoid-magic-numbers,readability-magic-numbers) Dictionary and context layout from RFC
// 7932.
inline auto literal_context(lz::history const &history, unsigned mode) noexcept -> unsigned
{
  auto const offset = mode * 2 * literal_codes;
  auto const last = history.available() == 0 ? 0U : std::to_integer<unsigned>(history.behind(1));
  auto const before = history.available() < 2 ? 0U : std::to_integer<unsigned>(history.behind(2));
  return data::contexts.at(offset + last) | data::contexts.at(offset + literal_codes + before);
}

inline constexpr std::array<unsigned, 25>
  word_bits{ 0, 0, 0, 0, 10, 10, 11, 11, 10, 10, 10, 10, 10, 9, 9, 8, 7, 7, 8, 7, 7, 6, 6, 5, 5 };
inline constexpr auto starts = []() constexpr -> auto {
  std::array<unsigned, word_bits.size() + 1> result{};
  for (unsigned i = 4; i < word_bits.size(); ++i) { result.at(i + 1) = result.at(i) + (i << word_bits.at(i)); }
  return result;
}();
static_assert(starts.back() == data::dictionary.size());

struct reference
{
  unsigned length_;
  unsigned index_;
};

class word
{
  std::array<std::byte, 37> buffer_{};
  unsigned size_{};

  void affix(unsigned code) noexcept
  {
    unsigned index = data::offsets.at(code);
    auto const length = data::affixes.at(index++);
    for (unsigned i = 0; i < length; ++i) { buffer_.at(size_++) = static_cast<std::byte>(data::affixes.at(index++)); }
  }

  // Ferment is the bytewise transform specified by section 8, including
  // its behavior on incomplete sequences. It is not Unicode folding.
  auto ferment(unsigned position) noexcept -> unsigned
  {
    auto const first = std::to_integer<unsigned>(buffer_.at(position));
    if (first < 192) {
      if (first >= 97 && first <= 122) { buffer_.at(position) ^= std::byte{ 32 }; }
      return 1;
    }
    auto const delta = first < 224 ? 1U : 2U;
    if (position + delta < size_) { buffer_.at(position + delta) ^= delta == 1 ? std::byte{ 32 } : std::byte{ 5 }; }
    return delta + 1;
  }

public:
  auto expand(reference ref) noexcept -> bool
  {
    auto const [length, number] = ref;
    if (length < 4 || length >= word_bits.size()) { return false; }
    auto const bits = word_bits.at(length);
    std::size_t const transform = number >> bits;
    if (transform >= data::transforms.size() / 3) { return false; }
    auto const index = number & ((1U << bits) - 1);
    auto const offset = starts.at(length) + (index * length);
    auto const kind = data::transforms.at((3 * transform) + 1);
    size_ = 0;
    affix(data::transforms.at(3 * transform));
    auto position = size_;
    auto const begin = kind > 11 ? kind - 11U : 0U;
    auto const end = kind < 10 ? length - std::min<unsigned>(length, kind) : length;
    for (unsigned i = begin; i < end; ++i) {
      buffer_.at(size_++) = static_cast<std::byte>(data::dictionary.at(offset + i));
    }
    if (kind == 10 || kind == 11) {
      while (position < size_) {
        position += ferment(position);
        if (kind == 10) { break; }
      }
    }
    affix(data::transforms.at((3 * transform) + 2));
    return true;
  }

  [[nodiscard]] auto view() const noexcept -> bytes { return bytes(buffer_).first(size_); }
};

// NOLINTEND(cppcoreguidelines-avoid-magic-numbers,readability-magic-numbers)
}// namespace dacoexec::detail::brotli
#endif
