//! DLW1 entries refer to contiguous phrases in the current plaintext.
#ifndef DACOEXEC_LZW_INPUT_DICTIONARY_HPP
#define DACOEXEC_LZW_INPUT_DICTIONARY_HPP
#include <algorithm>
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
    std::uint32_t start_;
    std::uint32_t size_;
  };

  // Only entries below next_ are read. Literals are implicit.
  std::array<phrase, extension_count> entries_;
  std::size_t next_ = literal_count;
  std::size_t previous_ = 0;

public:
  // Only live slots are initialized. Clearing every entry would charge
  // a table-sized operation on every compressed frame, even a single literal.
  // NOLINTNEXTLINE(cppcoreguidelines-pro-type-member-init,hicpp-member-init,hicpp-use-equals-default,modernize-use-equals-default)
  input_dictionary() noexcept {}

  ~input_dictionary() = default;
  input_dictionary(input_dictionary &&) = delete;
  auto operator=(input_dictionary &&) -> input_dictionary & = delete;
  input_dictionary(input_dictionary const &) = delete;
  auto operator=(input_dictionary const &) -> input_dictionary & = delete;

  auto expand(unsigned code, std::span<std::byte> scratch, std::size_t &produced, std::uint64_t position) noexcept
    -> result<void>
  {
    bool const forward = code == next_;
    if (code >= code_count || code > next_ || (forward && produced == 0)) {
      return result<void>::fail({ errc::invalid_payload, field::dictionary, position });
    }
    auto const start = produced;
    if (code < literal_count) {
      if (start == scratch.size()) {
        return result<void>::fail({ errc::invalid_payload, field::match_length, position });
      }
      scratch.subspan(produced++).front() = static_cast<std::byte>(code);
    } else {
      // A forward reference denotes the preceding phrase plus its own
      // first byte. All other references name a complete earlier slice.
      auto const plain = scratch.first(start);
      auto const bytes = forward ? plain.subspan(previous_) : existing(plain, code);
      auto const size = bytes.size() + static_cast<std::size_t>(forward);
      if (size > scratch.size() - start) {
        return result<void>::fail({ errc::invalid_payload, field::match_length, position });
      }
      std::ranges::copy(bytes, scratch.subspan(start).begin());
      produced += bytes.size();
      if (forward) { scratch.subspan(produced++).front() = bytes.front(); }
    }
    if (start != 0 && next_ < code_count) {
      // The first byte just produced immediately follows the previous
      // phrase. Both offsets fit the native 16 MiB frame bound.
      std::span(entries_).subspan(next_++ - literal_count).front() = { .start_ = static_cast<std::uint32_t>(previous_),
        .size_ = static_cast<std::uint32_t>(start - previous_ + 1) };
    }
    previous_ = start;
    return result<void>::success();
  }

private:
  [[nodiscard]] auto existing(std::span<std::byte const> plain, unsigned code) const noexcept
    -> std::span<std::byte const>
  {
    auto const &entry = std::span(entries_).subspan(code - literal_count).front();
    return plain.subspan(entry.start_, entry.size_);
  }
};
}// namespace dacoexec::detail::lzw
#endif
