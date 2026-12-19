//! One DBR1 payload, independent of framing and RAW fallback.
#ifndef DACOEXEC_BWT_RLE_PAYLOAD_HPP
#define DACOEXEC_BWT_RLE_PAYLOAD_HPP

#include <cstddef>
#include <cstdint>
#include <dacoexec/detail/bwt/transform.hpp>
#include <dacoexec/detail/mtf/list.hpp>
#include <dacoexec/detail/rle/packets.hpp>
#include <dacoexec/detail/support/endian.hpp>
#include <dacoexec/error.hpp>
#include <span>
#include <vector>

namespace dacoexec::detail::bwt_rle {
[[nodiscard]] inline auto encode_payload(std::span<std::byte const> input) -> std::vector<std::byte>
{
  auto block = bwt::transform(input);
  mtf::list symbols;
  for (auto &symbol : block.last_column_) { symbol = symbols.encode(symbol); }
  return rle::encode_prefixed_packets(block.last_column_, support::write_u32_le(block.primary_index_));
}

// The native reader bounds both sizes before entering this function.
[[nodiscard]] inline auto decode_payload(std::span<std::byte const> input, std::size_t size) -> std::vector<std::byte>
{
  constexpr auto row_size = sizeof(std::uint32_t);
  if (input.size() < row_size) { throw exception(errc::invalid_payload, "Missing DBR1 primary row"); }
  auto const row = support::read_u32_le(input.first<row_size>());
  if (row >= size) { throw exception(errc::invalid_payload, "DBR1 primary row out of range"); }

  auto column = rle::decode_packets(input.subspan(row_size), size);
  mtf::list symbols;
  for (auto &rank : column) { rank = symbols.decode(rank); }
  return bwt::inverse(column, row);
}
}// namespace dacoexec::detail::bwt_rle

#endif// DACOEXEC_BWT_RLE_PAYLOAD_HPP
