//! One independent move-to-front mapping over caller storage.
#ifndef DACOEXEC_DETAIL_MTF_BLOCK_HPP
#define DACOEXEC_DETAIL_MTF_BLOCK_HPP
#include <cstddef>
#include <dacoexec/detail/mtf/list.hpp>
#include <dacoexec/result.hpp>
#include <span>

namespace dacoexec::detail::mtf {
template<auto operation>
[[nodiscard]] inline auto map_block(std::span<std::byte const> input, std::span<std::byte> output) noexcept
  -> result<void>
{
  if (output.size() < input.size()) { return result<void>::fail({ errc::capacity_exceeded, field::output }); }
  list symbols;
  auto next = output.begin();
  for (auto value : input) { *next++ = (symbols.*operation)(value); }
  return result<void>::success();
}
}// namespace dacoexec::detail::mtf
#endif
