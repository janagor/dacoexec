//! Strict RFC 1952 framing over one or more independent DEFLATE payloads.
#ifndef DACOEXEC_DETAIL_GZIP_INPUT_STREAM_HPP
#define DACOEXEC_DETAIL_GZIP_INPUT_STREAM_HPP

#include <cstddef>
#include <cstdint>
#include <dacoexec/detail/codec/count.hpp>
#include <dacoexec/detail/deflate/stream_decoder.hpp>
#include <dacoexec/detail/gzip/header_reader.hpp>
#include <dacoexec/detail/support/crc32.hpp>
#include <span>

namespace dacoexec::detail::gzip {
class input_stream
{
  using outcome = codec::step_result;
  enum class stage : std::uint8_t { member_header, body, trailer, between };
  stage next_ = stage::member_header;
  header_reader reader_{};
  deflate::payload body_{};
  std::uint64_t limit_ = 0;

  struct member_crc
  {
    std::uint32_t value_ = 0;

    void update(std::span<std::byte const> bytes) noexcept { value_ = support::extend_crc32(value_, bytes); }
  } checksum_{};

  std::size_t trailer_bytes_ = 0;
  std::uint32_t expected_ = 0;
  std::uint32_t size_ = 0;

  auto trailer(codec::step_io &pages) noexcept -> outcome
  {
    constexpr auto word = sizeof(std::uint32_t);
    constexpr auto octet = deflate::octet;
    bool const crc = trailer_bytes_ < word;
    if (pages.input_.empty()) {
      return pages.missing(errc::truncated_input, crc ? field::checksum : field::member_size);
    }
    auto const value = std::to_integer<std::uint32_t>(pages.input_.front());
    auto const taken = pages.consume(1);
    if (auto const *error = taken.error_if()) { return outcome::fail(*error); }
    auto &destination = crc ? expected_ : size_;
    destination |= value << ((trailer_bytes_ % word) * octet);
    if (++trailer_bytes_ != trailer_size) { return outcome::success(step_status::yielded); }
    // ISIZE must be complete before a checksum error can be diagnosed.
    auto &progress = pages.state_.progress_;
    if (expected_ != checksum_.value_) {
      return outcome::fail({ errc::checksum_mismatch, field::checksum, progress.bit_offset_ - (trailer_size * octet) });
    }
    auto const member_bytes = progress.decoded_bytes_ - progress.verified_bytes_;
    if (size_ != isize(member_bytes)) {
      return outcome::fail({ errc::invalid_payload, field::member_size, progress.bit_offset_ - (word * octet) });
    }
    auto const counted = codec::advance_count(progress.members_, 1, field::member_count);
    if (auto const *error = counted.error_if()) { return outcome::fail(*error); }
    progress.verified_bytes_ = progress.decoded_bytes_;
    next_ = stage::between;
    return outcome::success(step_status::yielded);
  }

public:
  void reset(std::uint64_t limit) noexcept
  {
    next_ = stage::member_header;
    reader_ = {};
    limit_ = limit;
  }

  auto run(codec::step_io &pages, work_quota work) noexcept -> outcome
  {
    while (work != 0) {
      if (next_ == stage::body) {
        auto const status = body_.run(pages, work, checksum_);
        if (!status.has_value() || *status.value_if() != step_status::done) { return status; }
        next_ = stage::trailer;
        trailer_bytes_ = 0;
        expected_ = 0;
        size_ = 0;
        continue;
      }
      --work;
      if (next_ == stage::between) {
        if (pages.input_.empty()) { return deflate::require_eof(pages); }
        reader_ = {};
        next_ = stage::member_header;
      } else if (next_ == stage::member_header) {
        auto const status = reader_.advance(pages);
        if (!status.has_value() || *status.value_if() == step_status::need_input) { return status; }
        if (*status.value_if() == step_status::done) {
          // History and CRC restart. Reservations remain cumulative in progress.
          body_.reset(limit_);
          checksum_ = {};
          next_ = stage::body;
        }
      } else {
        auto const status = trailer(pages);
        if (!status.has_value() || *status.value_if() == step_status::need_input) { return status; }
      }
    }
    return outcome::success(step_status::yielded);
  }
};
}// namespace dacoexec::detail::gzip
#endif
