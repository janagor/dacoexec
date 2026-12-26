//! Prefix chains shared by DLW1 and variable-width GIF LZW.
#ifndef DACOEXEC_LZW_INPUT_DICTIONARY_HPP
#define DACOEXEC_LZW_INPUT_DICTIONARY_HPP
#include <array>
#include <cstddef>
#include <cstdint>
#include <dacoexec/detail/lzw/limits.hpp>
#include <dacoexec/errc.hpp>
#include <dacoexec/result.hpp>
#include <span>

namespace dacoexec::detail::lzw {
class input_dictionary
{
  struct phrase
  {
    std::uint16_t prefix_;
    std::uint16_t size_;
    std::byte suffix_;
  };

  // Only live slots below next_ are read. Literals are implicit. Reset
  // invalidates all extensions in constant time, including on repeated clears.
  std::array<phrase, code_count> entries_;
  unsigned literals_ = literal_count;
  unsigned first_ = literal_count;
  unsigned next_ = literal_count;
  unsigned previous_ = code_count;

  [[nodiscard]] auto length(unsigned code) const noexcept -> std::size_t
  { return code < literals_ ? 1U : entries_.at(code).size_; }

public:
  // Only live prefixes are read. Initializing the entire table for each
  // compressed frame would exceed a single work slice.
  // cppcheck-suppress uninitMemberVar
  // NOLINTNEXTLINE(cppcoreguidelines-pro-type-member-init,hicpp-member-init,hicpp-use-equals-default,modernize-use-equals-default)
  input_dictionary() noexcept {}

  ~input_dictionary() = default;
  input_dictionary(input_dictionary &&) = delete;
  auto operator=(input_dictionary &&) -> input_dictionary & = delete;
  input_dictionary(input_dictionary const &) = delete;
  auto operator=(input_dictionary const &) -> input_dictionary & = delete;

  void reset(unsigned literals, unsigned reserved) noexcept
  {
    literals_ = literals;
    first_ = literals + reserved;
    next_ = first_;
    previous_ = code_count;
  }

  [[nodiscard]] auto next() const noexcept -> unsigned { return next_; }

  auto expand(unsigned code, std::span<std::byte> scratch, std::size_t &produced, std::uint64_t position) noexcept
    -> result<void>
  {
    bool const forward = code == next_;
    if (code >= code_count || code > next_ || (code >= literals_ && code < first_)
        || (forward && previous_ == code_count)) {
      return result<void>::fail({ errc::invalid_payload, field::dictionary, position });
    }
    // A reference to the next slot expands the previous phrase followed
    // by its own first byte. Prefixes always point to earlier live slots.
    auto prefix = forward ? previous_ : code;
    auto const size = length(prefix);
    auto const total = size + static_cast<std::size_t>(forward);
    if (total > scratch.size() - produced) {
      return result<void>::fail({ errc::invalid_payload, field::match_length, position });
    }
    auto const output = scratch.subspan(produced, total);
    auto cursor = size;
    while (prefix >= literals_) {
      auto const &entry = entries_.at(prefix);
      output.subspan(--cursor).front() = entry.suffix_;
      prefix = entry.prefix_;
    }
    output.front() = static_cast<std::byte>(prefix);
    if (forward) { output.back() = output.front(); }
    if (previous_ != code_count && next_ < code_count) {
      entries_.at(next_++) = { .prefix_ = static_cast<std::uint16_t>(previous_),
        .size_ = static_cast<std::uint16_t>(length(previous_) + 1),
        .suffix_ = output.front() };
    }
    produced += total;
    previous_ = code;
    return result<void>::success();
  }
};
}// namespace dacoexec::detail::lzw
#endif
