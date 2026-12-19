//! \file
//! Indexed Burrows-Wheeler transform for unframed byte blocks.
#ifndef DACOEXEC_BWT_HPP
#define DACOEXEC_BWT_HPP

#include <cstddef>
#include <cstdint>
#include <dacoexec/detail/bwt/transform.hpp>
#include <span>
#include <vector>

namespace dacoexec::bwt {
//! Last column of the sorted rotations and zero-based row of the original block.
using block = detail::bwt::block;

//! Transform at most 16 MiB. Equal rotations are ordered by ascending start offset.
[[nodiscard]] inline auto transform(std::span<std::byte const> input) -> block { return detail::bwt::transform(input); }

//! Restore at most 16 MiB from the last column and primary row. Empty input requires row zero.
[[nodiscard]] inline auto inverse(std::span<std::byte const> last_column, std::uint32_t primary_index)
  -> std::vector<std::byte>
{ return detail::bwt::inverse(last_column, primary_index); }
}// namespace dacoexec::bwt
#endif// DACOEXEC_BWT_HPP
