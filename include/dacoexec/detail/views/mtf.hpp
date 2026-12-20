//! Incremental move-to-front mapping with one permutation per pass.
#ifndef DACOEXEC_VIEWS_MTF_HPP
#define DACOEXEC_VIEWS_MTF_HPP

#include <cstddef>
#include <dacoexec/detail/concepts.hpp>
#include <dacoexec/detail/mtf/list.hpp>
#include <dacoexec/detail/views/bytes.hpp>
#include <dacoexec/detail/views/transform.hpp>
#include <ranges>
#include <utility>

namespace dacoexec::detail::views {
template<auto operation> struct mtf_mapping
{
  mtf::list symbols_;

  [[nodiscard]] auto operator()(std::byte value) noexcept -> std::byte { return (symbols_.*operation)(value); }
};

template<auto operation> struct mtf_closure
{
  template<std::ranges::viewable_range R>
    requires byte_input_range<std::views::all_t<R>>
  [[nodiscard]] auto operator()(R &&source) const
  { return bytes_closure{}(std::forward<R>(source)) | transform_closure<mtf_mapping<operation>>{}; }

  template<std::ranges::viewable_range R>
    requires byte_input_range<std::views::all_t<R>>
  [[nodiscard]] friend auto operator|(R &&source, mtf_closure const &adaptor)
  { return adaptor(std::forward<R>(source)); }
};
}// namespace dacoexec::detail::views
#endif// DACOEXEC_VIEWS_MTF_HPP
