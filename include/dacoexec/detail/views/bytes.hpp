//! Normalize byte elements and expose independently owned byte vectors.
#ifndef DACOEXEC_VIEWS_BYTES_HPP
#define DACOEXEC_VIEWS_BYTES_HPP

#include <cstddef>
#include <dacoexec/detail/concepts.hpp>
#include <dacoexec/detail/support/byte.hpp>
#include <ranges>
#include <utility>

namespace dacoexec::detail::views {
struct bytes_closure
{
  template<std::ranges::viewable_range R>
    requires byte_input_range<std::views::all_t<R>>
  [[nodiscard]] constexpr auto operator()(R &&source) const
  {
    using value = std::ranges::range_value_t<R>;
    return std::views::transform(std::forward<R>(source), [](auto &&element) -> std::byte {
      return support::to_byte(static_cast<value>(std::forward<decltype(element)>(element)));
    });
  }

  template<std::ranges::viewable_range R>
    requires byte_input_range<std::views::all_t<R>>
  [[nodiscard]] friend constexpr auto operator|(R &&source, bytes_closure const &adaptor)
  { return adaptor(std::forward<R>(source)); }
};

}// namespace dacoexec::detail::views
#endif// DACOEXEC_VIEWS_BYTES_HPP
