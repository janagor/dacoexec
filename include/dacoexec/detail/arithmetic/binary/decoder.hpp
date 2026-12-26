//! \file
//! Integer binary arithmetic decoder; the caller supplies models and bit count.
#ifndef DACOEXEC_ARITHMETIC_BINARY_DECODER_HPP
#define DACOEXEC_ARITHMETIC_BINARY_DECODER_HPP

#include <cstddef>
#include <cstdint>
#include <dacoexec/detail/arithmetic/binary/code.hpp>
#include <dacoexec/detail/arithmetic/binary/model.hpp>
#include <span>

namespace dacoexec::detail::arithmetic {
class binary_arithmetic_decoder
{
public:
  //! Borrow the payload and initialize the code from exactly 32 MSB-first bits.
  explicit binary_arithmetic_decoder(std::span<std::byte const> payload) : payload_(payload)
  {
    while (code_.needs_bit()) { code_.feed(read_bit() != 0); }
  }

  [[nodiscard]] auto decode(binary_model const &probabilities) -> bool
  {
    require_active();
    auto const bit = code_.select(probabilities, 0);
    if (auto const *error = bit.error_if()) { throw ::dacoexec::exception(error->code_, "Invalid binary interval"); }
    while (code_.needs_bit()) { code_.feed(read_bit() != 0); }
    return *bit.value_if();
  }

  [[nodiscard]] auto decode_byte(binary_model const &probabilities) -> std::byte
  {
    unsigned byte = 0;
    for (unsigned index = 0; index < support::bits_per_byte; ++index) {
      byte = (byte << 1U) | static_cast<unsigned>(decode(probabilities));
    }
    return static_cast<std::byte>(byte);
  }

  //! Call after the externally known bit count. Verify the canonical terminal
  //! code and at most seven zero padding bits, rejecting trailing bytes.
  void finish()
  {
    require_active();
    if (!code_.terminal() || position_ != payload_.size() - (used_bits_ != 0 ? 1U : 0U)) { invalid_payload(); }
    while (used_bits_ != 0) {
      if (read_bit() != 0) { invalid_payload(); }
    }
    finished_ = true;
  }

private:
  [[noreturn]] static void invalid_payload()
  { throw ::dacoexec::exception(::dacoexec::errc::invalid_payload, "Invalid or truncated binary arithmetic payload"); }

  void require_active() const
  {
    if (finished_) {
      throw ::dacoexec::exception(::dacoexec::errc::invalid_state, "Binary arithmetic decoder already finished");
    }
  }

  auto read_bit() -> std::uint32_t
  {
    if (position_ == payload_.size()) { invalid_payload(); }
    auto const bit = (std::to_integer<unsigned>(payload_[position_]) >> (support::bits_per_byte - 1 - used_bits_)) & 1U;
    if (++used_bits_ == support::bits_per_byte) {
      used_bits_ = 0;
      ++position_;
    }
    return bit;
  }

  std::span<std::byte const> payload_;
  std::size_t position_ = 0;
  unsigned used_bits_ = 0;
  binary_code code_{};
  bool finished_ = false;
};
}// namespace dacoexec::detail::arithmetic
#endif// DACOEXEC_ARITHMETIC_BINARY_DECODER_HPP
