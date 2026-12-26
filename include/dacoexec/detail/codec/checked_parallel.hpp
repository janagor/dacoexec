//! Ordered acquisition and checked worker results for framed archives.
#ifndef DACOEXEC_CODEC_CHECKED_PARALLEL_HPP
#define DACOEXEC_CODEC_CHECKED_PARALLEL_HPP
#include <array>
#include <cstddef>
#include <cstdint>
#include <dacoexec/detail/codec/count.hpp>
#include <dacoexec/detail/codec/frame_header.hpp>
#include <dacoexec/detail/codec/native_fields.hpp>
#include <dacoexec/detail/codec/step.hpp>
#include <dacoexec/detail/codec/stream_statistics.hpp>
#include <dacoexec/detail/io/output_sink.hpp>
#include <dacoexec/detail/support/byte.hpp>
#include <dacoexec/result.hpp>
#include <optional>
#include <ranges>
#include <span>
#include <utility>
#include <vector>

namespace dacoexec::detail::codec {
struct owned_body
{
  native_header header_;
  std::uint64_t start_;
  std::vector<std::byte> bytes_;
};

struct verified_body
{
  std::vector<std::byte> bytes_;
  std::optional<failure> diagnostic_;
};

// The source reserves every byte of output before dispatch. Workers use
// exactly the same expansion and verification transitions as strict steps.
template<class Format> struct verify_body
{
  auto operator()(owned_body body) const -> verified_body
  {
    typename Format::frame_type frame{ .header_ = body.header_, .body_start_ = body.start_ };
    std::vector<std::byte> plain;
    if (body.header_.kind_ == native_kind::raw) {
      // The header check established equal sizes. Verify the acquired
      // plaintext in place without materializing another frame.
      plain = std::move(body.bytes_);
      frame.produced_ = plain.size();
      frame.left_ = 0;
    } else {
      session state{};
      state.progress_.bit_offset_ = body.start_;
      state.final_bytes_ = body.bytes_.size();
      step_io pages{ .state_ = state, .input_ = body.bytes_, .output_ = {} };
      auto const ready = Format::preflight(frame, pages);
      if (auto const *error = ready.error_if()) { return { .bytes_ = {}, .diagnostic_ = *error }; }
      plain.resize(body.header_.uncompressed_size_);
      while (!pages.input_.empty()) {
        auto const status = frame.expand(pages, plain);
        if (auto const *error = status.error_if()) { return { .bytes_ = {}, .diagnostic_ = *error }; }
      }
    }
    for (;;) {
      auto const checked = frame.verify(plain);
      if (auto const *error = checked.error_if()) { return { .bytes_ = {}, .diagnostic_ = *error }; }
      if (*checked.value_if()) { return { .bytes_ = std::move(plain), .diagnostic_ = std::nullopt }; }
    }
  }
};

template<std::ranges::view V, io::byte_output_sink Sink, class Format> struct checked_decode_source
{
  using input_type = owned_body;
  using result_type = verified_body;
  std::optional<failure> diagnostic_;
  V source_;
  Sink *sink_;
  Format::limits_type limits_;
  std::optional<std::ranges::iterator_t<V>> cursor_;
  std::optional<std::ranges::sentinel_t<V>> end_;
  std::uint64_t bits_ = 0;
  bool done_ = false;
  stream_statistics stats_{};

  checked_decode_source(V source, Sink *sink, Format::limits_type limits)
    : source_(std::move(source)), sink_(sink), limits_(limits)
  {}

  auto read(std::span<std::byte> bytes, field operation) -> bool
  {
    if (!cursor_ || !end_) {
      diagnostic_ = failure{ errc::invalid_state, field::session };
      return false;
    }
    for (auto &value : bytes) {
      if (*cursor_ == *end_) {
        diagnostic_ = failure{ errc::truncated_archive, operation, bits_ };
        return false;
      }
      auto const moved = advance_bytes_as_bits(bits_, 1);
      if (auto const *error = moved.error_if()) {
        diagnostic_ = *error;
        return false;
      }
      value = support::to_byte(static_cast<std::ranges::range_value_t<V>>(**cursor_));
      ++*cursor_;
    }
    return true;
  }

  void initialize()
  {
    if (limits_.max_frame_size_ == 0 || limits_.max_frame_size_ > native_max_frame) {
      diagnostic_ = failure{ errc::invalid_argument, field::limits };
      return;
    }
    cursor_.emplace(std::ranges::begin(source_));
    end_.emplace(std::ranges::end(source_));
    native_signature header{};
    constexpr std::size_t magic_size = 4;
    if (!read(std::span(header).first(magic_size), field::signature)
        || !read(std::span(header).subspan(magic_size), field::reserved)) {
      return;
    }
    auto const valid = check_signature(header, Format::signature);
    if (auto const *error = valid.error_if()) { diagnostic_ = *error; }
  }

  auto next() -> std::optional<owned_body>
  {
    if (done_) { return std::nullopt; }
    std::array<std::byte, frame_header_size> header{};
    auto fields = std::span(header);
    if (!read(fields.first(size_field_offset), field::frame_tag)
        || !read(fields.subspan(size_field_offset, sizeof(std::uint32_t)), field::plain_size)
        || !read(fields.subspan(payload_field_offset, sizeof(std::uint32_t)), field::payload_size)
        || !read(fields.subspan(crc_field_offset), field::checksum)) {
      return std::nullopt;
    }
    auto const parsed = checked_native_header<Format::alternate>(header,
      { .limit_ = limits_.max_frame_size_, .remaining_ = limits_.max_output_bytes_ - stats_.output_bytes_ },
      bits_);
    if (auto const *error = parsed.error_if()) {
      diagnostic_ = *error;
      return std::nullopt;
    }
    auto const &value = *parsed.value_if();
    if (value.kind_ == native_kind::end) {
      done_ = true;
      if (!cursor_ || !end_) {
        diagnostic_ = failure{ errc::invalid_state, field::session };
        return std::nullopt;
      }
      if (*cursor_ != *end_) { diagnostic_ = failure{ errc::invalid_archive, field::end_of_stream, bits_ }; }
      return std::nullopt;
    }
    stats_.output_bytes_ += value.uncompressed_size_;
    auto const count = advance_count(stats_.frames_, 1, field::frame_count);
    if (auto const *error = count.error_if()) {
      diagnostic_ = *error;
      return std::nullopt;
    }
    auto const metadata = Format::metadata_size(value.kind_);
    owned_body frame{ .header_ = value, .start_ = bits_, .bytes_ = {} };
    frame.bytes_.resize(metadata + value.payload_size_);
    if (!read(std::span(frame.bytes_).first(metadata), field::literal_tree)
        || !read(std::span(frame.bytes_).subspan(metadata), field::body)) {
      return std::nullopt;
    }
    return frame;
  }

  void commit(verified_body block) { io::write_bytes(*sink_, block.bytes_); }

  auto finish() noexcept -> stream_statistics
  {
    stats_.input_bytes_ = bits_ / support::bits_per_byte;
    return stats_;
  }
};
}// namespace dacoexec::detail::codec
#endif
