//! RFC 1951 section 3.1.1. Fields start in the low bits of each byte.
#ifndef DACOEXEC_DEFLATE_BITS_HPP
#define DACOEXEC_DEFLATE_BITS_HPP

#include <cstddef>
#include <cstdint>
#include <dacoexec/detail/codec/stream_statistics.hpp>
#include <dacoexec/detail/concepts.hpp>
#include <dacoexec/detail/io/output_sink.hpp>
#include <dacoexec/detail/support/byte.hpp>
#include <dacoexec/error.hpp>
#include <functional>
#include <limits>
#include <ranges>
#include <span>

namespace dacoexec::detail::deflate {
inline constexpr unsigned octet = support::bits_per_byte;
inline constexpr unsigned max_field_bits = 16;// LEN and NLEN
inline constexpr unsigned max_code_bits = 15;

// At most seven buffered bits plus one field fit in the accumulator.
[[nodiscard]] inline auto field_mask(unsigned width) -> std::uint32_t
{
  if (width > max_field_bits) { throw exception(errc::invalid_argument, "DEFLATE field too wide"); }
  return (std::uint32_t{ 1 } << width) - 1;
}

// Borrow the source and fetch only bytes needed for the current field.
template<byte_input_range R> class bit_reader
{
public:
  explicit bit_reader(R &source) : cursor_(std::ranges::begin(source)), end_(std::ranges::end(source)) {}

  [[nodiscard]] auto read(unsigned width) -> unsigned
  {
    auto const mask = field_mask(width);
    while (pending_ < width) {
      if (cursor_ == end_) { throw exception(errc::truncated_input, "Short DEFLATE field"); }
      auto const value = support::to_byte(static_cast<std::ranges::range_value_t<R>>(*cursor_));
      ++cursor_;
      buffer_ |= std::to_integer<std::uint32_t>(value) << pending_;
      pending_ += octet;
    }
    auto const value = buffer_ & mask;
    buffer_ >>= width;
    pending_ -= width;
    codec::checked_add(position_, width);
    return value;
  }

  void align()
  {
    codec::checked_add(position_, pending_);
    pending_ = 0;
    buffer_ = 0;
  }

  [[nodiscard]] auto position() const noexcept -> std::uint64_t { return position_; }

  [[nodiscard]] auto empty() const -> bool { return pending_ == 0 && cursor_ == end_; }

private:
  std::ranges::iterator_t<R> cursor_;
  std::ranges::sentinel_t<R> end_;
  std::uint64_t position_ = 0;
  std::uint32_t buffer_ = 0;
  unsigned pending_ = 0;
};

template<io::byte_output_sink S> class bit_writer
{
public:
  explicit bit_writer(S &sink) : sink_(sink) {}

  void write(std::uint32_t value, unsigned width)
  {
    if (value > field_mask(width)) { throw exception(errc::invalid_argument, "DEFLATE field does not fit"); }
    codec::checked_add(position_, width);
    buffer_ |= value << pending_;
    pending_ += width;
    while (pending_ >= octet) {
      auto const byte = static_cast<std::byte>(buffer_);
      sink_.get().write(std::span(&byte, 1));
      buffer_ >>= octet;
      pending_ -= octet;
    }
  }

  // Stored data starts at a byte boundary and can go straight to the sink.
  void write_aligned(std::span<std::byte const> bytes)
  {
    if (pending_ != 0) { throw exception(errc::invalid_argument, "Unaligned DEFLATE data"); }
    if (!bytes.empty()) {
      if (bytes.size() > std::numeric_limits<std::uint64_t>::max() / octet) {
        throw exception(errc::numeric_overflow, "DEFLATE bit count overflow");
      }
      codec::checked_add(position_, static_cast<std::uint64_t>(bytes.size()) * octet);
      sink_.get().write(bytes);
    }
  }

  // Huffman words alone are transmitted most significant code bit first.
  void write_code(unsigned code, unsigned width)
  {
    if (width == 0 || width > max_code_bits || code > field_mask(width)) {
      throw exception(errc::invalid_argument, "Invalid DEFLATE code");
    }
    unsigned reversed = 0;
    for (unsigned index = 0; index < width; ++index) {
      reversed = (reversed << 1U) | (code & 1U);
      code >>= 1U;
    }
    write(reversed, width);
  }

  void align()
  {
    if (pending_ != 0) { write(0, octet - pending_); }
  }

  [[nodiscard]] auto position() const noexcept -> std::uint64_t { return position_; }

private:
  std::reference_wrapper<S> sink_;
  std::uint64_t position_ = 0;
  std::uint32_t buffer_ = 0;
  unsigned pending_ = 0;
};
}// namespace dacoexec::detail::deflate
#endif// DACOEXEC_DEFLATE_BITS_HPP
