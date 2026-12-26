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

template<class Visit> auto visit_runs(std::span<std::byte const> encoded, Visit visit) -> void
{
  while (!encoded.empty()) {
    auto const value = encoded.front();
    std::size_t count = 0;
    while (count < run_prefix && !encoded.empty() && encoded.front() == value) {
      encoded = encoded.subspan(1);
      ++count;
    }
    if (count == run_prefix) {
      if (encoded.empty()) { throw exception(errc::invalid_payload, "Missing bzip2 run count"); }
      count += std::to_integer<unsigned>(encoded.front());
      encoded = encoded.subspan(1);
    }
    visit(value, count);
  }
}

// Verify first, then replay the same bounded run records. No expanded
// plaintext buffer is required, even for blocks of maximal runs.
template<io::byte_output_sink S>
auto publish(std::span<std::byte const> encoded, std::uint32_t expected, S &sink, std::uint64_t remaining)
  -> std::uint64_t
{
  block_crc crc;
  std::uint64_t size = 0;
  visit_runs(encoded, [&](std::byte value, std::size_t count) -> void {
    if (count > remaining - size) { throw exception(errc::output_limit_exceeded, "bzip2 output limit exceeded"); }
    size += count;
    crc.append(value, count);
  });
  if (crc.value() != expected) { throw exception(errc::checksum_mismatch, "Invalid bzip2 block CRC"); }
  constexpr std::size_t buffer_size = 4096;
  std::array<std::byte, buffer_size> buffer{};
  std::size_t used = 0;
  visit_runs(encoded, [&](std::byte value, std::size_t count) -> void {
    if (count > buffer.size() - used) {
      io::write_bytes(sink, std::span(buffer).first(used));
      used = 0;
    }
    auto chunk = std::span(buffer).subspan(used, count);
    std::ranges::fill(chunk, value);
    used += count;
  });
  if (used != 0) { io::write_bytes(sink, std::span(buffer).first(used)); }
  return size;
}
}// namespace dacoexec::detail::bzip2
#endif
