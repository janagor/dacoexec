//! \file
//! Byte-oriented range decoder; the caller supplies models and symbol count.
#ifndef DACOEXEC_ARITHMETIC_RANGE_DECODER_HPP
#define DACOEXEC_ARITHMETIC_RANGE_DECODER_HPP

#include <dacoexec/detail/arithmetic/range/code.hpp>
#include <dacoexec/detail/arithmetic/range/common.hpp>
#include <span>

namespace dacoexec::detail::arithmetic {
class range_decoder
{
public:
  //! The borrowed payload must remain valid throughout decoding.
  explicit range_decoder(std::span<std::byte const> payload) : payload_(payload) { normalize(); }

  //! Return a cumulative slot without changing the state. Look up its symbol
  //! in the model, then call decode() with that symbol's interval and total.
  [[nodiscard]] auto cumulative(std::uint32_t total) const -> std::uint32_t
  {
    require_active();
    validate_range_total(total);
    auto const slot = code_.cumulative(total, { 0 });
    if (!slot.has_value()) { invalid_payload(); }
    return *slot.value_if();
  }

  void decode(std::uint32_t cumulative, std::uint32_t frequency, std::uint32_t total)
  {
    require_active();
    validate_range_interval(cumulative, frequency, total);
    if (!code_.select(cumulative, frequency, total, { 0 }).has_value()) { invalid_payload(); }
    normalize();
  }

  //! Call after the externally known symbol count. Reject unconsumed bytes
  //! and a nonzero terminal code. This is a termination check, not a checksum.
  void finish()
  {
    require_active();
    if (!code_.finish(payload_.size(), { 0 }).has_value()) { invalid_payload(); }
    finished_ = true;
  }

private:
  [[noreturn]] static void invalid_payload()
  { throw ::dacoexec::exception(::dacoexec::errc::invalid_payload, "Invalid or truncated range payload"); }

  void require_active() const
  {
    if (finished_) { throw ::dacoexec::exception(::dacoexec::errc::invalid_state, "Range decoder already finished"); }
  }

  void normalize()
  {
    while (code_.needs_byte()) {
      if (payload_.empty() || !code_.feed(payload_.front(), 0).has_value()) { invalid_payload(); }
      payload_ = payload_.subspan(1);
    }
  }

  std::span<std::byte const> payload_;
  range_code code_{};
  bool finished_ = false;
};
}// namespace dacoexec::detail::arithmetic
#endif// DACOEXEC_ARITHMETIC_RANGE_DECODER_HPP
