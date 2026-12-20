//! Single-pass wire reader with checked byte accounting.
#ifndef DACOEXEC_DETAIL_IO_FRAME_READER_HPP
#define DACOEXEC_DETAIL_IO_FRAME_READER_HPP
#include <array>
#include <cstddef>
#include <cstdint>
#include <dacoexec/detail/codec/stream_statistics.hpp>
#include <dacoexec/detail/concepts.hpp>
#include <dacoexec/detail/support/byte.hpp>
#include <dacoexec/detail/support/endian.hpp>
#include <dacoexec/error.hpp>
#include <ranges>
#include <span>

namespace dacoexec::detail::io {
template<byte_input_range R> class frame_reader
{
  std::ranges::iterator_t<R> cursor_;
  std::ranges::sentinel_t<R> end_;
  std::uint64_t total_ = 0;

public:
  explicit frame_reader(R &source) : cursor_(std::ranges::begin(source)), end_(std::ranges::end(source)) {}

  [[nodiscard]] auto empty() const -> bool { return cursor_ == end_; }

  [[nodiscard]] auto total() const -> std::uint64_t { return total_; }

  [[nodiscard]] auto next() -> std::byte
  {
    if (empty()) { throw exception(errc::truncated_input, "Truncated frame"); }
    codec::checked_add(total_, 1);
    auto const byte = support::to_byte(static_cast<std::ranges::range_value_t<R>>(*cursor_));
    std::ranges::advance(cursor_, 1);
    return byte;
  }

  void read(std::span<std::byte> bytes)
  {
    for (auto &byte : bytes) { byte = next(); }
  }

  [[nodiscard]] auto word() -> std::uint32_t
  {
    std::array<std::byte, sizeof(std::uint32_t)> bytes{};
    read(bytes);
    return support::read_u32_le(bytes);
  }
};

}// namespace dacoexec::detail::io
#endif
