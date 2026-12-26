//! Single-pass input acquisition and ordered serialization for native workers.
#ifndef DACOEXEC_CODEC_CHECKED_ENCODE_SOURCE_HPP
#define DACOEXEC_CODEC_CHECKED_ENCODE_SOURCE_HPP
#include <cstddef>
#include <cstdint>
#include <dacoexec/detail/byte_block.hpp>
#include <dacoexec/detail/codec/count.hpp>
#include <dacoexec/detail/codec/frame_header.hpp>
#include <dacoexec/detail/codec/native_fields.hpp>
#include <dacoexec/detail/codec/output_frame.hpp>
#include <dacoexec/detail/codec/stream_statistics.hpp>
#include <dacoexec/detail/io/output_sink.hpp>
#include <dacoexec/detail/support/byte.hpp>
#include <dacoexec/errc.hpp>
#include <dacoexec/result.hpp>
#include <optional>
#include <ranges>
#include <span>
#include <utility>
#include <vector>

namespace dacoexec::detail::codec {
template<class Payload> struct staged_frame
{
  output_frame<Payload> frame_{};
  std::vector<std::byte> raw_;
  std::optional<failure> diagnostic_;
};

struct default_profile
{
};

template<class Payload, class Options = default_profile> struct prepare_frame
{
  Options options_{};

  auto operator()(byte_block block) const -> staged_frame<Payload>
  {
    staged_frame<Payload> output;
    if constexpr (requires { output.frame_.candidate_.configure(options_); }) {
      output.frame_.candidate_.configure(options_);
    }
    auto const status = output.frame_.prepare(block.bytes_);
    if (auto const *error = status.error_if()) {
      output.diagnostic_ = *error;
    } else if (output.frame_.header_.kind_ == native_kind::raw) {
      // Each worker builds one frame. Drop the rejected buffer before the
      // result waits in its slot. Only the sequential writer reuses it.
      std::vector<std::byte>{}.swap(output.frame_.candidate_.payload_);
      output.raw_ = std::move(block.bytes_);
    }
    return output;
  }
};

template<std::ranges::view V, io::byte_output_sink Sink, class Payload, native_signature signature, class Options>
struct checked_encode_source
{
  using input_type = byte_block;
  using result_type = staged_frame<Payload>;
  std::optional<failure> diagnostic_;
  V source_;
  Sink *sink_;
  Options options_;
  std::optional<std::ranges::iterator_t<V>> cursor_;
  std::optional<std::ranges::sentinel_t<V>> end_;
  stream_statistics stats_{};

  checked_encode_source(V input, Sink *sink, Options options)
    : source_(std::move(input)), sink_(sink), options_(options)
  {}

  auto write(std::span<std::byte const> bytes) -> result<void>
  {
    auto const moved = advance_count(stats_.output_bytes_, bytes.size(), field::output);
    if (!moved.has_value() || bytes.empty()) { return moved; }
    return io::write_bytes(*sink_, bytes);
  }

  void initialize()
  {
    if (options_.block_size_ == 0 || options_.block_size_ > native_max_frame) {
      diagnostic_ = failure{ errc::invalid_argument, field::limits };
      return;
    }
    if constexpr (requires { Payload::validate(options_); }) {
      auto const valid = Payload::validate(options_);
      if (auto const *error = valid.error_if()) {
        diagnostic_ = *error;
        return;
      }
    }
    auto const status = write(signature);
    if (auto const *error = status.error_if()) {
      diagnostic_ = *error;
      return;
    }
    cursor_.emplace(std::ranges::begin(source_));
    end_.emplace(std::ranges::end(source_));
  }

  auto next() -> std::optional<byte_block>
  {
    if (!cursor_ || !end_) {
      diagnostic_ = failure{ errc::invalid_state, field::session };
      return std::nullopt;
    }
    if (*cursor_ == *end_) { return std::nullopt; }
    byte_block block{ stats_.frames_, {} };
    block.bytes_.reserve(options_.block_size_);
    while (block.bytes_.size() < options_.block_size_ && *cursor_ != *end_) {
      block.bytes_.push_back(support::to_byte(static_cast<std::ranges::range_value_t<V>>(**cursor_)));
      ++*cursor_;
    }
    auto const count = advance_count(stats_.input_bytes_, block.bytes_.size(), field::input);
    if (auto const *error = count.error_if()) {
      diagnostic_ = *error;
      return std::nullopt;
    }
    // Every frame contributes at least one already-counted byte.
    ++stats_.frames_;
    return block;
  }

  void commit(result_type frame)
  {
    auto const status = frame.frame_.emit(*this, frame.raw_);
    if (auto const *error = status.error_if()) { diagnostic_ = *error; }
  }

  auto finish() -> stream_statistics
  {
    auto const status = write(encode_frame_header(native_header{}));
    if (auto const *error = status.error_if()) { diagnostic_ = *error; }
    return stats_;
  }
};
}// namespace dacoexec::detail::codec
#endif
