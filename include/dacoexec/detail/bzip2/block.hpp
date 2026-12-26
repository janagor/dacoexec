//! bzip2 CRC and first-stage run records.
#ifndef DACOEXEC_DETAIL_BZIP2_BLOCK_HPP
#define DACOEXEC_DETAIL_BZIP2_BLOCK_HPP

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <dacoexec/detail/bzip2/common.hpp>
#include <dacoexec/detail/codec/stream_statistics.hpp>
#include <dacoexec/detail/concepts.hpp>
#include <dacoexec/detail/io/output_sink.hpp>
#include <dacoexec/detail/support/byte.hpp>
#include <dacoexec/error.hpp>
#include <ranges>
#include <span>
#include <utility>
#include <vector>

namespace dacoexec::detail::bzip2 {
[[nodiscard]] inline auto block_limit(std::size_t level) -> std::size_t
{
  if (level == 0 || level > max_level) { throw exception(errc::invalid_argument, "bzip2 level must be 1 through 9"); }
  return level * level_unit;
}

// Keep one pending run across arbitrary source boundaries. Only commit the
// checksum to a block after checking that the entire record fits there.
template<byte_input_range R, class Emit> auto split_blocks(R &source, std::size_t limit, Emit emit) -> std::uint64_t
{
  std::vector<std::byte> block;
  block.reserve(limit);
  block_crc crc;
  std::uint64_t total = 0;
  auto const append = [&](std::byte value, std::size_t count) -> void {
    codec::checked_add(total, count);
    auto const record_size = count < run_prefix ? count : run_prefix + 1;
    if (record_size > limit - block.size()) {
      emit(std::span<std::byte const>(block), crc.value());
      block.clear();
      crc = {};
    }
    crc.append(value, count);
    block.insert(block.end(), std::min(count, run_prefix), value);
    if (count >= run_prefix) { block.push_back(static_cast<std::byte>(count - run_prefix)); }
  };
  std::byte pending{};
  std::size_t copies = 0;
  for (auto &&item : source) {
    auto const value = support::to_byte(static_cast<std::ranges::range_value_t<R>>(std::forward<decltype(item)>(item)));
    if (copies != 0 && (pending != value || copies == max_run)) {
      append(pending, copies);
      copies = 0;
    }
    pending = value;
    ++copies;
  }
  if (copies != 0) { append(pending, copies); }
  if (!block.empty()) { emit(std::span<std::byte const>(block), crc.value()); }
  return total;
}

}// namespace dacoexec::detail::bzip2
#endif
