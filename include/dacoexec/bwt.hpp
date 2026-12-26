//! \file
//! Indexed Burrows-Wheeler transform for unframed byte blocks.
#ifndef DACOEXEC_BWT_HPP
#define DACOEXEC_BWT_HPP

#include <cstddef>
#include <cstdint>
#include <dacoexec/detail/bwt/inverse.hpp>
#include <dacoexec/detail/bwt/transform.hpp>
#include <dacoexec/result.hpp>
#include <span>

namespace dacoexec::bwt {
//! Write N last-column bytes for N input bytes (at most 16 MiB).
//! The returned zero-based primary row is zero for an empty block.
//! Input and output must be disjoint. The cyclic sorter can allocate.
[[nodiscard]] inline auto transform(std::span<std::byte const> input, std::span<std::byte> output)
  -> result<std::uint32_t>
{ return detail::bwt::write_column(input, output); }

//! Scratch bytes for the inverse operation. Zero for empty and over-limit blocks.
[[nodiscard]] constexpr auto workspace_size(std::size_t count) noexcept -> std::size_t
{ return detail::bwt::workspace_size(count); }

//! Recover the column length in bytes. Use disjoint spans. Empty input requires row zero.
[[nodiscard]] inline auto inverse(std::span<std::byte const> column,
  std::uint32_t primary_index,
  std::span<std::byte> output,
  std::span<std::byte> scratch) noexcept -> result<void>
{ return detail::bwt::restore_column(column, primary_index, output, scratch); }
}// namespace dacoexec::bwt
#endif// DACOEXEC_BWT_HPP
