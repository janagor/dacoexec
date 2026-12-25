//! Resumable RFC 1950 input framing.
#ifndef DACOEXEC_DETAIL_ZLIB_INPUT_STREAM_HPP
#define DACOEXEC_DETAIL_ZLIB_INPUT_STREAM_HPP

#include <cstddef>
#include <cstdint>
#include <dacoexec/detail/codec/trace.hpp>
#include <dacoexec/detail/deflate/stream_decoder.hpp>
#include <dacoexec/detail/zlib/format.hpp>
#include <dacoexec/trace.hpp>

namespace dacoexec::detail::zlib {
class input_stream
{
  using outcome = codec::step_result;
  static constexpr unsigned method_mask = 0x0f;
  enum class stage : std::uint8_t { method, flags, body, trailer, eof };
  stage next_ = stage::method;
  adler32 checksum_{};
  std::uint32_t expected_ = 0;
  std::size_t trailer_bytes_ = 0;
  unsigned cmf_ = 0;
  deflate::payload body_{};
  std::uint64_t limit_ = 0;

  auto start(unsigned flags) noexcept -> outcome
  {
    constexpr unsigned method = 8;
    constexpr unsigned max_info = 7;
    constexpr unsigned divisor = 31;
    constexpr unsigned dictionary = 0x20;
    constexpr unsigned dictionary_bit = deflate::octet + 5;
    constexpr unsigned info_bit = 4;
    auto const info = cmf_ >> info_bit;
    if (((cmf_ << deflate::octet) | flags) % divisor != 0) {
      return outcome::fail({ errc::invalid_archive, field::flags, deflate::octet });
    }
    if (info > max_info) { return outcome::fail({ errc::invalid_archive, field::window, info_bit }); }
    if ((cmf_ & method_mask) != method) { return outcome::fail({ errc::unsupported_coder, field::method, 0 }); }
    if ((flags & dictionary) != 0) {
      return outcome::fail({ errc::unsupported_coder, field::dictionary, dictionary_bit });
    }
    body_.reset(limit_, { .bytes_ = 1U << (info + deflate::octet) });
    next_ = stage::body;
    return outcome::success(step_status::yielded);
  }

  auto framing_byte(auto &pages) noexcept -> outcome
  {
    if (pages.input_.empty()) {
      if (next_ == stage::trailer) { return pages.missing(errc::truncated_input, field::checksum); }
      return pages.missing(errc::truncated_input, next_ == stage::method ? field::method : field::flags);
    }
    auto const byte = std::to_integer<unsigned>(pages.input_.front());
    auto const taken = pages.consume(1);
    if (auto const *error = taken.error_if()) { return outcome::fail(*error); }
    if (next_ == stage::method) {
      if constexpr (codec::observed<decltype(pages)>) {
        constexpr unsigned width = 4;
        pages.record(0, { 0, width }, {}, trace::field_value{ trace::part::method, byte & method_mask });
        pages.framing(trace::part::window, width, byte >> width);
      }
      cmf_ = byte;
      next_ = stage::flags;
    } else if (next_ == stage::flags) {
      if constexpr (codec::observed<decltype(pages)>) { pages.framing(trace::part::flags, deflate::octet, byte); }
      auto const status = start(byte);
      if constexpr (codec::observed<decltype(pages)>) {
        if (status.has_value()) { pages.open(trace::layer::payload); }
      }
      return status;
    } else {
      expected_ = (expected_ << deflate::octet) | byte;
      if (++trailer_bytes_ == trailer_size) {
        if constexpr (codec::observed<decltype(pages)>) {
          auto const &progress = pages.state_.progress_;
          auto const end = progress.bit_offset_;
          auto const offset = end - (trailer_size * deflate::octet);
          pages.framing(trace::part::adler32, offset, expected_);
          pages.check(
            trace::part::adler32, { offset, end }, { 0, progress.decoded_bytes_ }, expected_, checksum_.value());
        }
        if (expected_ != checksum_.value()) {
          return outcome::fail({ errc::checksum_mismatch,
            field::checksum,
            pages.state_.progress_.bit_offset_ - (trailer_size * deflate::octet) });
        }
        next_ = stage::eof;
      }
    }
    return outcome::success(step_status::yielded);
  }

public:
  void reset(std::uint64_t limit) noexcept
  {
    next_ = stage::method;
    checksum_ = {};
    expected_ = 0;
    trailer_bytes_ = 0;
    limit_ = limit;
  }

  auto run(auto &pages, work_quota work) noexcept -> outcome
  {
    while (work != 0) {
      if constexpr (codec::observed<decltype(pages)>) {
        if (pages.stopped()) { return outcome::success(step_status::cancelled); }
      }
      if (next_ == stage::body) {
        auto const status = body_.run(pages, work, checksum_);
        if (!status.has_value() || *status.value_if() != step_status::done) { return status; }
        if constexpr (codec::observed<decltype(pages)>) { pages.end_payload(2U * deflate::octet); }
        next_ = stage::trailer;
        continue;
      }
      --work;
      if (next_ == stage::eof) {
        auto const status = deflate::require_eof(pages);
        if (status.has_value() && *status.value_if() == step_status::done) {
          auto &progress = pages.state_.progress_;
          progress.verified_bytes_ = progress.decoded_bytes_;
        }
        return status;
      }
      auto const status = framing_byte(pages);
      if (!status.has_value() || *status.value_if() == step_status::need_input) { return status; }
    }
    return outcome::success(step_status::yielded);
  }
};
}// namespace dacoexec::detail::zlib
#endif
