//! Bounded RFC 1952 header parser. One transition consumes one byte.
#ifndef DACOEXEC_DETAIL_GZIP_HEADER_READER_HPP
#define DACOEXEC_DETAIL_GZIP_HEADER_READER_HPP
#include <cstddef>
#include <cstdint>
#include <dacoexec/detail/codec/step.hpp>
#include <dacoexec/detail/codec/trace.hpp>
#include <dacoexec/detail/gzip/format.hpp>
#include <dacoexec/detail/support/crc32.hpp>
#include <dacoexec/trace.hpp>
#include <span>

namespace dacoexec::detail::gzip {
class header_reader
{
  using outcome = codec::step_result;
  enum class stage : std::uint8_t {
    id1,
    id2,
    method,
    flags,
    metadata,
    xlen_low,
    xlen_high,
    extra,
    name,
    comment,
    crc_low,
    crc_high,
    done
  };
  stage next_ = stage::id1;
  unsigned flags_ = 0;
  unsigned remaining_ = 0;
  std::uint32_t checksum_ = 0;
  unsigned low_ = 0;
  std::uint64_t section_ = 0;

  void optional() noexcept
  {
    constexpr unsigned fhcrc = 2;
    constexpr unsigned extra = 4;
    constexpr unsigned name = 8;
    constexpr unsigned comment = 16;
    if ((flags_ & extra) != 0) {
      flags_ &= ~extra;
      next_ = stage::xlen_low;
    } else if ((flags_ & name) != 0) {
      flags_ &= ~name;
      next_ = stage::name;
    } else if ((flags_ & comment) != 0) {
      flags_ &= ~comment;
      next_ = stage::comment;
    } else {
      next_ = (flags_ & fhcrc) != 0 ? stage::crc_low : stage::done;
    }
  }

  [[nodiscard]] auto operation() const noexcept -> field
  {
    switch (next_) {
    case stage::id1:
    case stage::id2:
      return field::signature;
    case stage::method:
      return field::method;
    case stage::flags:
      return field::flags;
    case stage::metadata:
      return field::input;
    case stage::xlen_low:
    case stage::xlen_high:
    case stage::extra:
      return field::extra;
    case stage::name:
      return field::name;
    case stage::comment:
      return field::comment;
    case stage::crc_low:
    case stage::crc_high:
      return field::header_checksum;
    case stage::done:
      return field::body;
    }
    return field::session;
  }

  auto signature(std::byte byte, decode_progress const &progress) noexcept -> outcome
  {
    bool const first = next_ == stage::id1;
    if (byte != (first ? header.front() : std::get<1>(header))) {
      auto const code = progress.members_ == 0 ? errc::invalid_archive : errc::invalid_payload;
      std::uint64_t const length = first ? 1U : 2U;
      return outcome::fail({ code, field::signature, progress.bit_offset_ - (length * support::bits_per_byte) });
    }
    next_ = first ? stage::id2 : stage::method;
    return outcome::success(step_status::yielded);
  }

public:
  [[nodiscard]] auto initial() const noexcept -> bool { return next_ == stage::id1; }

  auto advance(auto &pages) noexcept -> outcome
  {
    if (pages.input_.empty()) { return pages.missing(errc::truncated_input, operation()); }
    auto const &progress = pages.state_.progress_;
    auto const start = progress.bit_offset_;
    auto const byte = pages.input_.front();
    auto const value = std::to_integer<unsigned>(byte);
    auto const taken = pages.consume(1);
    if (auto const *error = taken.error_if()) { return outcome::fail(*error); }
    if (next_ != stage::crc_low && next_ != stage::crc_high) {
      checksum_ = support::extend_crc32(checksum_, std::span(&byte, 1));
    }
    constexpr unsigned reserved = 0xe0;
    constexpr unsigned metadata = 6;
    constexpr auto octet = support::bits_per_byte;
    switch (next_) {
    case stage::id1:
    case stage::id2:
      if constexpr (codec::observed<decltype(pages)>) {
        if (next_ == stage::id2) {
          pages.framing(
            trace::part::signature, start - octet, std::to_integer<unsigned>(header.front()) | (value << octet));
        }
      }
      return signature(byte, progress);
    case stage::method:
      if constexpr (codec::observed<decltype(pages)>) { pages.framing(trace::part::method, start, value); }
      if (byte != std::get<2>(header)) { return outcome::fail({ errc::unsupported_coder, field::method, start }); }
      next_ = stage::flags;
      break;
    case stage::flags:
      if constexpr (codec::observed<decltype(pages)>) {
        pages.framing(trace::part::flags, start, value);
        section_ = progress.bit_offset_;
      }
      if ((value & reserved) != 0) { return outcome::fail({ errc::invalid_archive, field::flags, start }); }
      flags_ = value;
      remaining_ = metadata;
      next_ = stage::metadata;
      break;
    case stage::metadata:
    case stage::extra:
      if (--remaining_ == 0) {
        if constexpr (codec::observed<decltype(pages)>) {
          pages.framing(next_ == stage::metadata ? trace::part::metadata : trace::part::extra,
            section_,
            (progress.bit_offset_ - section_) / octet);
          section_ = progress.bit_offset_;
        }
        optional();
      }
      break;
    case stage::xlen_low:
      low_ = value;
      next_ = stage::xlen_high;
      break;
    case stage::xlen_high:
      remaining_ = low_ | (value << octet);
      if constexpr (codec::observed<decltype(pages)>) {
        pages.framing(trace::part::extra_length, start - octet, remaining_);
        section_ = progress.bit_offset_;
        if (remaining_ == 0) { pages.framing(trace::part::extra, section_, 0); }
      }
      if (remaining_ == 0) {
        optional();
      } else {
        next_ = stage::extra;
      }
      break;
    case stage::name:
    case stage::comment:
      if (value == 0) {
        if constexpr (codec::observed<decltype(pages)>) {
          pages.framing(next_ == stage::name ? trace::part::name : trace::part::comment,
            section_,
            (progress.bit_offset_ - section_) / octet);
          section_ = progress.bit_offset_;
        }
        optional();
      }
      break;
    case stage::crc_low:
      low_ = value;
      next_ = stage::crc_high;
      break;
    case stage::crc_high:
      if constexpr (codec::observed<decltype(pages)>) {
        auto const expected = low_ | (value << octet);
        pages.framing(trace::part::header_crc, start - octet, expected);
        pages.check(trace::part::header_crc,
          { start - octet, progress.bit_offset_ },
          { progress.decoded_bytes_, progress.decoded_bytes_ },
          expected,
          static_cast<std::uint16_t>(checksum_));
      }
      if ((low_ | (value << octet)) != static_cast<std::uint16_t>(checksum_)) {
        return outcome::fail({ errc::checksum_mismatch, field::header_checksum, start - octet });
      }
      next_ = stage::done;
      break;
    case stage::done:
      return outcome::fail({ errc::invalid_state, field::session });
    }
    return outcome::success(next_ == stage::done ? step_status::done : step_status::yielded);
  }
};
}// namespace dacoexec::detail::gzip
#endif
