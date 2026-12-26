//! \file
//! Reversible move-to-front transform for unframed byte blocks.
#ifndef DACOEXEC_MTF_HPP
#define DACOEXEC_MTF_HPP

#include <cstddef>
#include <dacoexec/detail/mtf/block.hpp>
#include <dacoexec/detail/mtf/list.hpp>
#include <dacoexec/result.hpp>
#include <span>

namespace dacoexec::mtf {
//! Emit each symbol's zero-based rank, starting with symbols in ascending order.
[[nodiscard]] inline auto encode(std::span<std::byte const> input, std::span<std::byte> output) noexcept -> result<void>
{ return detail::mtf::map_block<&detail::mtf::list::encode>(input, output); }

//! Restore one independently encoded block. Every byte is a valid rank.
[[nodiscard]] inline auto decode(std::span<std::byte const> ranks, std::span<std::byte> output) noexcept -> result<void>
{ return detail::mtf::map_block<&detail::mtf::list::decode>(ranks, output); }
}// namespace dacoexec::mtf
#endif// DACOEXEC_MTF_HPP
