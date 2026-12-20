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

struct bwt_decode
{
  [[nodiscard]] auto operator()(::dacoexec::bwt::block const &input) const -> std::vector<std::byte>
  { return ::dacoexec::bwt::inverse(input.last_column_, input.primary_index_); }
};
}// namespace dacoexec::detail::views
#endif// DACOEXEC_VIEWS_BWT_HPP
