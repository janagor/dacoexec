//! Per-block mappings for the indexed Burrows-Wheeler transform.
#ifndef DACOEXEC_VIEWS_BWT_HPP
#define DACOEXEC_VIEWS_BWT_HPP

#include <cstddef>
#include <dacoexec/bwt.hpp>
#include <span>
#include <vector>

namespace dacoexec::detail::views {
struct bwt_encode
{
  [[nodiscard]] auto operator()(std::span<std::byte const> input) const -> ::dacoexec::bwt::block
  { return ::dacoexec::bwt::transform(input); }
};
}// namespace dacoexec::detail::views
#endif// DACOEXEC_VIEWS_BWT_HPP
