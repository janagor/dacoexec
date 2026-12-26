//! Frame-local LZ78 phrases are contiguous slices of decoded plaintext.
#ifndef DACOEXEC_LZ78_INPUT_DICTIONARY_HPP
#define DACOEXEC_LZ78_INPUT_DICTIONARY_HPP
#include <array>
#include <cstddef>
#include <cstdint>
#include <dacoexec/errc.hpp>
#include <dacoexec/result.hpp>
#include <limits>
#include <optional>
#include <span>

namespace dacoexec::detail::lz78 {
struct expansion
{
  std::size_t start_ = 0;
  std::size_t count_ = 0;
};

// Each inserted phrase begins where the preceding one ended. The first
// and next links index only the children of a single parent (at most
// 256). Their last plaintext bytes identify the corresponding edges.
class input_dictionary
{
  static constexpr auto reset_index = std::numeric_limits<std::uint16_t>::max();

  struct node
  {
    std::uint32_t end_;
    std::uint16_t first_;
    std::uint16_t next_;
  };

  // At all times only slots [0, used_) are live. Each is assigned before
  // linking it. Reinitializing just the root forgets every prior edge.
  std::array<node, reset_index> nodes_;
  std::uint16_t used_ = 1;

  auto entry(std::uint16_t index) noexcept -> node & { return std::span(nodes_).subspan(index).front(); }

public:
  // Only live slots are initialized. Clearing every entry would charge
  // a table-sized operation on every compressed frame, even a single literal.
  // NOLINTNEXTLINE(cppcoreguidelines-pro-type-member-init,hicpp-member-init)
  input_dictionary() noexcept { nodes_.front() = {}; }

  ~input_dictionary() = default;
  input_dictionary(input_dictionary &&) = delete;
  auto operator=(input_dictionary &&) -> input_dictionary & = delete;
  input_dictionary(input_dictionary const &) = delete;
  auto operator=(input_dictionary const &) -> input_dictionary & = delete;

  // The caller supplies produced plaintext at the start of the frame,
  // followed by exactly remaining bytes of available output.
  auto prepare(std::uint16_t parent,
    std::optional<std::byte> suffix,
    std::uint64_t position,
    std::span<std::byte const> history,
    std::size_t remaining) noexcept -> result<expansion>
  {
    using outcome = result<expansion>;
    if (parent >= used_ || (parent == 0 && !suffix)) {
      return outcome::fail({ errc::invalid_payload, field::dictionary, position });
    }
    auto &prefix = entry(parent);
    auto const start = parent == 0 ? prefix.end_ : entry(static_cast<std::uint16_t>(parent - 1)).end_;
    auto const count = prefix.end_ - start;
    auto const width = static_cast<std::size_t>(count) + static_cast<std::size_t>(suffix.has_value());
    if (width > remaining) { return outcome::fail({ errc::invalid_payload, field::match_length, position }); }
    if (suffix) {
      for (auto child = prefix.first_; child != 0; child = entry(child).next_) {
        if (history.first(entry(child).end_).back() == *suffix) {
          constexpr auto index_bits = 16U;
          return outcome::fail({ errc::invalid_payload, field::dictionary, position + index_bits });
        }
      }
      auto const end = static_cast<std::uint32_t>(history.size() + width);
      if (used_ == reset_index) {
        nodes_.front() = { .end_ = end, .first_ = 0, .next_ = 0 };
        used_ = 1;
      } else {
        entry(used_) = { .end_ = end, .first_ = 0, .next_ = prefix.first_ };
        prefix.first_ = used_++;
      }
    }
    return outcome::success({ .start_ = start, .count_ = count });
  }
};
}// namespace dacoexec::detail::lz78
#endif
