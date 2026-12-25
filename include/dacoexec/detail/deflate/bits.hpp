//! RFC 1951 section 3.1.1. Fields start in the low bits of each byte.
#ifndef DACOEXEC_DEFLATE_BITS_HPP
#define DACOEXEC_DEFLATE_BITS_HPP

#include <cstddef>
#include <cstdint>
#include <dacoexec/detail/codec/stream_statistics.hpp>
#include <dacoexec/detail/deflate/input_bits.hpp>
#include <dacoexec/detail/io/output_sink.hpp>
#include <dacoexec/error.hpp>
#include <functional>
#include <limits>
#include <span>

namespace dacoexec::detail::deflate {
// At most seven buffered bits plus one field fit in the accumulator.
[[nodiscard]] inline auto field_mask(unsigned width) -> std::uint32_t
{
  if (width > max_field_bits) { throw exception(errc::invalid_argument, "DEFLATE field too wide"); }
  return (std::uint32_t{ 1 } << width) - 1;
}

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
      codec::checked_add(position_, bytes.size() * std::uint64_t{ octet });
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
