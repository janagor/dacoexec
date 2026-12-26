//! Incrementally materialize disjoint byte blocks on demand.
#ifndef DACOEXEC_VIEWS_PARTITION_HPP
#define DACOEXEC_VIEWS_PARTITION_HPP
#include <cstddef>
#include <dacoexec/detail/concepts.hpp>
#include <dacoexec/detail/support/buffer.hpp>
#include <dacoexec/detail/support/byte.hpp>
#include <dacoexec/detail/views/chunk_view.hpp>
#include <dacoexec/result.hpp>
#include <optional>
#include <ranges>
#include <span>
#include <utility>
#include <vector>

namespace dacoexec::detail::views {
template<std::ranges::view V>
  requires byte_input_range<V>
class block_source
{
public:
  block_source(V source, std::size_t limit) : source_(std::move(source)), limit_(limit) {}

  [[nodiscard]] auto next() -> std::span<std::vector<std::byte>>
  {
    // Release the prior vector before a new allocation, including at EOF.
    current_ = std::vector<std::byte>{};
    if (!cursor_) { cursor_.emplace(std::ranges::begin(source_)); }
    auto const last = std::ranges::end(source_);
    std::vector<std::byte> bytes;
    while (bytes.size() < limit_ && *cursor_ != last) {
      if (bytes.size() == bytes.capacity()) { bytes.reserve(support::next_block_capacity(bytes.capacity(), limit_)); }
      using value = std::ranges::range_value_t<V>;
      bytes.push_back(support::to_byte(static_cast<value>(**cursor_)));
      ++*cursor_;
    }
    if (bytes.empty()) { return {}; }
    current_ = std::move(bytes);
    return { &current_, 1 };
  }

private:
  V source_;
  std::size_t limit_;
  std::optional<std::ranges::iterator_t<V>> cursor_;
  std::vector<std::byte> current_;
};

class partition
{
public:
  [[nodiscard]] static constexpr auto make(std::size_t size) noexcept
  {
    if (size == 0) { return result<partition>::fail({ errc::invalid_argument, field::limits }); }
    return result<partition>::success(partition(size));
  }

  template<std::ranges::viewable_range R>
    requires byte_input_range<std::views::all_t<R>>
  [[nodiscard]] auto operator()(R &&source) const
  {
    using producer = block_source<std::views::all_t<R>>;
    return chunk_view<producer>{ producer{ std::views::all(std::forward<R>(source)), size_ } };
  }

  template<std::ranges::viewable_range R>
    requires byte_input_range<std::views::all_t<R>>
  [[nodiscard]] friend auto operator|(R &&source, partition const &adaptor)
  { return adaptor(std::forward<R>(source)); }

private:
  explicit constexpr partition(std::size_t size) noexcept : size_(size) {}

  std::size_t size_;
};
}// namespace dacoexec::detail::views
#endif
