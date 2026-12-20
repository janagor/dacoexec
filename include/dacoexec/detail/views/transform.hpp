//! Single-pass mappings that cache one result across repeated dereferences.
#ifndef DACOEXEC_VIEWS_TRANSFORM_HPP
#define DACOEXEC_VIEWS_TRANSFORM_HPP

#include <concepts>
#include <dacoexec/detail/views/chunk_view.hpp>
#include <optional>
#include <ranges>
#include <span>
#include <type_traits>
#include <utility>

namespace dacoexec::detail::views {
template<std::ranges::input_range V, class Mapping> class mapped_producer
{
  using result = std::invoke_result_t<Mapping &, std::ranges::range_reference_t<V>>;

public:
  explicit mapped_producer(V source) : source_(std::move(source)) {}

  [[nodiscard]] auto next() -> std::span<result>
  {
    if (!cursor_) {
      cursor_.emplace(std::ranges::begin(source_));
    } else {
      // Incrementing the source may allocate the next block.
      current_.reset();
      ++*cursor_;
    }
    if (*cursor_ == std::ranges::end(source_)) { return {}; }
    current_.emplace(map_(**cursor_));
    return { &*current_, 1 };
  }

private:
  V source_;
  std::optional<std::ranges::iterator_t<V>> cursor_;
  Mapping map_;
  std::optional<result> current_;
};

template<class Mapping> struct transform_closure
{
  template<std::ranges::viewable_range R>
    requires std::ranges::input_range<R> && std::invocable<Mapping &, std::ranges::range_reference_t<R>>
  [[nodiscard]] auto operator()(R &&source) const
  {
    using producer = mapped_producer<std::views::all_t<R>, Mapping>;
    return chunk_view<producer>{ producer{ std::views::all(std::forward<R>(source)) } };
  }

  template<std::ranges::viewable_range R>
    requires requires(transform_closure const &adaptor, R &&range) { adaptor(std::forward<R>(range)); }
  [[nodiscard]] friend auto operator|(R &&source, transform_closure const &adaptor)
  { return adaptor(std::forward<R>(source)); }
};
}// namespace dacoexec::detail::views
#endif// DACOEXEC_VIEWS_TRANSFORM_HPP
