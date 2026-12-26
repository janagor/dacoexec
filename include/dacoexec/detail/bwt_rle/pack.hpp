//! Greedy packets over a move-to-front last column, including the primary row.
#ifndef DACOEXEC_BWT_RLE_PACK_HPP
#define DACOEXEC_BWT_RLE_PACK_HPP
#include <cstddef>
#include <dacoexec/detail/bwt/transform.hpp>
#include <dacoexec/detail/codec/native_fields.hpp>
#include <dacoexec/detail/mtf/block.hpp>
#include <dacoexec/detail/mtf/list.hpp>
#include <dacoexec/detail/rle/packets.hpp>
#include <dacoexec/detail/support/endian.hpp>
#include <dacoexec/result.hpp>
#include <span>
#include <vector>

namespace dacoexec::detail::bwt_rle {
struct candidate
{
  std::vector<std::byte> payload_;

  [[nodiscard]] static auto metadata() noexcept -> std::span<std::byte const> { return {}; }

  auto build(std::span<std::byte const> input) -> result<codec::native_kind>
  {
    using outcome = result<codec::native_kind>;
    static_assert(bwt::block_limit == codec::native_max_frame);
    if (input.empty() || input.size() > bwt::block_limit) {
      return outcome::fail({ errc::invalid_argument, field::plain_size });
    }
    auto block = bwt::transform_block(input);
    auto const transformed = mtf::map_block<&mtf::list::encode>(block.last_column_, block.last_column_);
    if (auto const *error = transformed.error_if()) { return outcome::fail(*error); }
    auto const encoded = rle::build_packets(block.last_column_, support::write_u32_le(block.primary_index_), payload_);
    if (auto const *error = encoded.error_if()) { return outcome::fail(*error); }
    return outcome::success(payload_.size() < input.size() ? codec::native_kind::compressed : codec::native_kind::raw);
  }
};
}// namespace dacoexec::detail::bwt_rle
#endif
