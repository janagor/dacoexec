//! Low-bit-first token groups shared by D771 and DSS1.
#ifndef DACOEXEC_LZ77_GROUPED_BODY_HPP
#define DACOEXEC_LZ77_GROUPED_BODY_HPP
#include <array>
#include <cstddef>
#include <cstdint>
#include <dacoexec/detail/codec/input_frame.hpp>
#include <dacoexec/detail/codec/step.hpp>
#include <dacoexec/detail/lz77/checked_match.hpp>
#include <dacoexec/detail/support/byte.hpp>
#include <dacoexec/errc.hpp>
#include <dacoexec/result.hpp>
#include <span>

namespace dacoexec::detail::lz77 {
template<class Profile> struct grouped_body
{
  std::uint64_t flag_bit_ = 0;
  std::uint64_t distance_bit_ = 0;
  unsigned flags_ = 0;
  unsigned slots_ = 0;
  std::array<std::byte, Profile::width> bytes_{};
  std::size_t filled_ = 0;

  [[nodiscard]] auto literal() const noexcept -> bool { return ((flags_ & 1U) != 0) == Profile::literal_flag; }

  [[nodiscard]] auto missing_field() const noexcept -> field
  {
    if (slots_ == 0) { return field::flags; }
    if (literal()) { return field::body; }
    return filled_ < sizeof(std::uint16_t) ? field::match_distance : field::match_length;
  }

  auto expand(codec::input_frame<grouped_body> &frame, codec::step_io &pages, std::span<std::byte> scratch) noexcept
    -> result<void>
  {
    auto const start = pages.state_.progress_.bit_offset_;
    if (frame.produced_ == scratch.size()) { return result<void>::fail({ errc::invalid_payload, field::body, start }); }
    auto const value = pages.input_.front();
    auto const moved = pages.consume(1);
    if (!moved.has_value()) { return moved; }
    --frame.left_;
    if (slots_ == 0) {
      flag_bit_ = start;
      flags_ = std::to_integer<unsigned>(value);
      slots_ = support::bits_per_byte;
    } else {
      if (literal()) {
        scratch.subspan(frame.produced_++).front() = value;
      } else {
        if (filled_ == 0) { distance_bit_ = start; }
        std::span(bytes_).subspan(filled_++).front() = value;
        if (filled_ == bytes_.size()) {
          auto const copy = expand_match<Profile::window, Profile::longest>(
            scratch, frame.produced_, Profile::unpack(bytes_, distance_bit_));
          if (!copy.has_value()) { return copy; }
          filled_ = 0;
        }
      }
      if (filled_ == 0) {
        flags_ >>= 1U;
        --slots_;
        ++flag_bit_;
      }
    }
    auto const next = pages.state_.progress_.bit_offset_;
    if (frame.produced_ == scratch.size()) {
      if (flags_ != 0) { return result<void>::fail({ errc::invalid_payload, field::padding, flag_bit_ }); }
      if (frame.left_ != 0) { return result<void>::fail({ errc::invalid_payload, field::body, next }); }
    } else if (frame.left_ == 0) {
      return result<void>::fail({ errc::invalid_payload, missing_field(), next });
    }
    return result<void>::success();
  }
};
}// namespace dacoexec::detail::lz77
#endif
