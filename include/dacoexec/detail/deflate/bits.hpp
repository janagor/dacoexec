//! RFC 1951 section 3.1.1. Fields start in the low bits of each byte.
#ifndef DACOEXEC_DEFLATE_BITS_HPP
#define DACOEXEC_DEFLATE_BITS_HPP

#include <concepts>
#include <cstddef>
#include <cstdint>
#include <dacoexec/detail/codec/count.hpp>
#include <dacoexec/detail/deflate/input_bits.hpp>
#include <dacoexec/errc.hpp>
#include <dacoexec/result.hpp>
#include <functional>
#include <limits>
#include <span>

namespace dacoexec::detail::deflate {
constexpr auto padding(std::uint64_t position) noexcept -> unsigned
{ return static_cast<unsigned>((octet - (position % octet)) % octet); }

// Inputs are checked before shifting. At most seven buffered bits plus
// one field fit in the accumulator. A failure ends this writer's lifetime.
template<class Sink> class bit_writer
{
  std::reference_wrapper<Sink> sink_;
  std::uint64_t position_ = 0;
  std::uint32_t buffer_ = 0;
  unsigned pending_ = 0;

  auto send(std::span<std::byte const> bytes) -> result<void>
  {
    if constexpr (std::same_as<decltype(sink_.get().write(bytes)), void>) {
      sink_.get().write(bytes);
      return result<void>::success();
    } else {
      return sink_.get().write(bytes);
    }
  }

public:
  explicit bit_writer(Sink &sink) : sink_(sink) {}

  [[nodiscard]] auto write(std::uint32_t value, unsigned width) -> result<void>
  {
    if (width > max_field_bits || (value >> width) != 0) {
      return result<void>::fail({ errc::invalid_argument, field::output });
    }
    auto const checked = codec::advance_count(position_, width, field::output);
    if (!checked.has_value()) { return checked; }
    buffer_ |= value << pending_;
    pending_ += width;
    while (pending_ >= octet) {
      auto const byte = static_cast<std::byte>(buffer_);
      auto const written = send(std::span(&byte, 1));
      if (!written.has_value()) { return written; }
      buffer_ >>= octet;
      pending_ -= octet;
    }
    return result<void>::success();
  }

  [[nodiscard]] auto write_aligned(std::span<std::byte const> bytes) -> result<void>
  {
    if (pending_ != 0) { return result<void>::fail({ errc::invalid_argument, field::output }); }
    if (bytes.empty()) { return result<void>::success(); }
    if (bytes.size() > (std::numeric_limits<std::uint64_t>::max() - position_) / octet) {
      return result<void>::fail({ errc::numeric_overflow, field::output });
    }
    position_ += bytes.size() * std::uint64_t{ octet };
    return send(bytes);
  }

  // Huffman words alone are transmitted most significant code bit first.
  [[nodiscard]] auto write_code(unsigned code, unsigned width) -> result<void>
  {
    if (width == 0 || width > max_code_bits || (code >> width) != 0) {
      return result<void>::fail({ errc::invalid_argument, field::output });
    }
    unsigned reversed = 0;
    for (unsigned index = 0; index < width; ++index) {
      reversed = (reversed << 1U) | (code & 1U);
      code >>= 1U;
    }
    return write(reversed, width);
  }

  [[nodiscard]] auto align() -> result<void>
  { return pending_ == 0 ? result<void>::success() : write(0, octet - pending_); }

  [[nodiscard]] auto position() const noexcept -> std::uint64_t { return position_; }
};

// Cost the exact same symbols and fields as the writer.
struct bit_count
{
  std::uint64_t bits_ = 0;

  auto write(unsigned /*value*/, unsigned width) noexcept -> result<void>
  { return codec::advance_count(bits_, width, field::output); }

  auto write_code(unsigned value, unsigned width) noexcept -> result<void> { return write(value, width); }

  auto cost(std::uint64_t offset, bool final) const noexcept -> result<std::uint64_t>
  {
    auto total = bits_;
    if (final) {
      auto const counted = codec::advance_count(total, padding((offset % octet) + (bits_ % octet)), field::output);
      if (auto const *error = counted.error_if()) { return result<std::uint64_t>::fail(*error); }
    }
    return result<std::uint64_t>::success(total);
  }
};

struct stored_extent
{
  std::uint64_t offset_;
  std::uint64_t bytes_;
};

constexpr auto stored_cost(stored_extent data) noexcept -> result<std::uint64_t>
{
  auto const [offset, size] = data;
  constexpr unsigned header = 3;
  auto const framing = header + padding((offset % octet) + header) + (2U * max_field_bits);
  if (size > (std::numeric_limits<std::uint64_t>::max() - framing) / octet) {
    return result<std::uint64_t>::fail({ errc::numeric_overflow, field::output });
  }
  return result<std::uint64_t>::success(framing + (size * octet));
}
}// namespace dacoexec::detail::deflate
#endif
