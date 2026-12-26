//! Shared native archive writer. Borrow the original bytes for RAW fallback.
#ifndef DACOEXEC_CODEC_OUTPUT_FRAME_HPP
#define DACOEXEC_CODEC_OUTPUT_FRAME_HPP

#include <cstddef>
#include <cstdint>
#include <dacoexec/detail/codec/encode_io.hpp>
#include <dacoexec/detail/codec/frame_header.hpp>
#include <dacoexec/detail/codec/native_fields.hpp>
#include <dacoexec/detail/support/crc32.hpp>
#include <dacoexec/encoder.hpp>
#include <dacoexec/errc.hpp>
#include <dacoexec/result.hpp>
#include <span>
#include <stop_token>

namespace dacoexec::detail::codec {
template<class Payload> struct output_frame
{
  Payload candidate_;
  native_header header_{};

  auto prepare(std::span<std::byte const> plain) -> result<void>
  {
    if (plain.empty() || plain.size() > native_max_frame) {
      return result<void>::fail({ errc::invalid_argument, field::plain_size });
    }
    auto const selected = candidate_.build(plain);
    if (auto const *error = selected.error_if()) { return result<void>::fail(*error); }
    auto const kind = *selected.value_if();
    auto const count = kind == native_kind::raw ? plain.size() : candidate_.payload_.size();
    if (count == 0 || count > native_max_frame) {
      return result<void>::fail({ errc::invalid_state, field::payload_size });
    }
    header_ = { .kind_ = kind,
      .uncompressed_size_ = static_cast<std::uint32_t>(plain.size()),
      .payload_size_ = static_cast<std::uint32_t>(count),
      .crc32_ = support::crc32(plain) };
    return result<void>::success();
  }

  auto emit(auto &output, std::span<std::byte const> plain) const -> result<void>
  {
    auto const header = output.write(encode_frame_header(header_));
    if (!header.has_value()) { return header; }
    if (header_.kind_ == native_kind::raw) { return output.write(plain); }
    auto const metadata = output.write(candidate_.metadata());
    if (!metadata.has_value()) { return metadata; }
    return output.write(candidate_.payload_);
  }
};

template<class Output, class Payload, native_signature signature> struct archive_writer
{
  Output destination_;
  output_frame<Payload> frame_{};

  auto start() -> result<void> { return destination_.write(signature); }

  auto write(std::span<std::byte const> plain, bool /*final*/) -> result<void>
  {
    auto const prepared = frame_.prepare(plain);
    if (!prepared.has_value()) { return prepared; }
    return frame_.emit(destination_, plain);
  }

  auto finish(encode_statistics & /*stats*/) -> result<void>
  { return destination_.write(encode_frame_header(native_header{})); }
};

template<class Payload, native_signature signature>
auto encode_archive(encode_source auto &source, encode_sink auto &sink, auto options, std::stop_token const &stop)
  -> encode_result
{
  if constexpr (requires { Payload::validate(options); }) {
    auto const checked = Payload::validate(options);
    if (auto const *error = checked.error_if()) { return encode_result::fail(*error); }
  }
  return encode_stream(source, sink, options, stop, { .maximum_ = native_max_frame }, [&](auto output) -> auto {
    archive_writer<decltype(output), Payload, signature> writer{ .destination_ = output };
    if constexpr (requires { writer.frame_.candidate_.configure(options); }) {
      writer.frame_.candidate_.configure(options);
    }
    return writer;
  });
}
}// namespace dacoexec::detail::codec
#endif
