//! Shared incremental session for raw, zlib and gzip streams.
#ifndef DACOEXEC_DEFLATE_STREAM_DECODER_HPP
#define DACOEXEC_DEFLATE_STREAM_DECODER_HPP

#include <cstddef>
#include <cstdint>
#include <dacoexec/decoder.hpp>
#include <dacoexec/detail/codec/step.hpp>
#include <dacoexec/detail/deflate/payload.hpp>
#include <dacoexec/errc.hpp>
#include <dacoexec/result.hpp>
#include <dacoexec/trace.hpp>
#include <limits>
#include <span>

namespace dacoexec::detail::deflate {
struct stream_limits
{
  std::uint64_t max_output_bytes_ = std::numeric_limits<std::uint64_t>::max();
};

inline auto require_eof(codec::step_io const &pages) noexcept -> codec::step_result
{
  if (!pages.input_.empty()) {
    return codec::step_result::fail(
      { errc::invalid_payload, field::end_of_stream, pages.state_.progress_.bit_offset_ });
  }
  return codec::step_result::success(pages.state_.final_ ? step_status::done : step_status::need_input);
}

class raw_stream
{
  payload body_{};
  bool aligned_ = false;

public:
  void reset(std::uint64_t limit) noexcept
  {
    body_.reset(limit);
    aligned_ = false;
  }

  auto run(codec::step_io &pages, work_quota work) noexcept -> codec::step_result
  {
    if (!aligned_) {
      unchecked_stream checksum;
      auto const status = body_.run(pages, work, checksum);
      if (!status.has_value() || *status.value_if() != step_status::done) { return status; }
      aligned_ = true;
      if (work == 0) { return codec::step_result::success(step_status::yielded); }
    }
    return require_eof(pages);
  }
};

template<class Format> class stream_decoder
{
  codec::session state_{};
  Format format_{};
  enum class mode : std::uint8_t { fresh, observed, ordinary };
  mode mode_ = mode::fresh;

  auto begin(std::size_t input_size, bool final, work_quota work, mode requested) noexcept -> result<void>
  {
    auto const started = state_.begin(input_size, final, work);
    if (!started.has_value()) { return started; }
    if (mode_ != mode::fresh && mode_ != requested) {
      state_.active_ = false;
      return result<void>::fail({ errc::invalid_argument, field::session });
    }
    mode_ = requested;
    return started;
  }


public:
  stream_decoder() = default;
  stream_decoder(stream_decoder const &) = delete;
  auto operator=(stream_decoder const &) -> stream_decoder & = delete;
  stream_decoder(stream_decoder &&) = delete;
  auto operator=(stream_decoder &&) -> stream_decoder & = delete;
  ~stream_decoder() = default;

  auto reset(stream_limits limits = {}) noexcept -> result<void>
  {
    state_.reset();
    mode_ = mode::fresh;
    format_.reset(limits.max_output_bytes_);
    return result<void>::success();
  }

  auto step(std::span<std::byte const> input, bool final, std::span<std::byte> output, work_quota work) noexcept
    -> codec::step_result
  {
    auto const started = begin(input.size(), final, work, mode::ordinary);
    if (auto const *error = started.error_if()) { return codec::step_result::fail(*error); }
    codec::step_io pages{ .state_ = state_, .input_ = input, .output_ = output };
    return state_.finish(format_.run(pages, work));
  }

  // The observer and its borrowed records live only for this call.
  auto step(std::span<std::byte const> input,
    bool final,
    std::span<std::byte> output,
    work_quota work,
    trace::observer auto &observer) noexcept -> codec::step_result
  {
    auto const first = mode_ == mode::fresh;
    auto const started = begin(input.size(), final, work, mode::observed);
    if (auto const *error = started.error_if()) { return codec::step_result::fail(*error); }
    if (first) {
      trace::event const event{ .sequence_ = 1,
        .member_ = 0,
        .block_ = 0,
        .bits_ = {},
        .bytes_ = {},
        .data_ = trace::scope{ .layer_ = trace::layer::stream, .boundary_ = trace::boundary::begin } };
      static_cast<void>(observer(event));
    }
    codec::step_io pages{ .state_ = state_, .input_ = input, .output_ = output };
    auto const status = state_.finish(format_.run(pages, work));
    if (!state_.active_) {
      auto const &progress = state_.progress_;
      trace::end terminal{};
      if (auto const *error = status.error_if()) { terminal.error_ = *error; }
      trace::event const event{ .sequence_ = 2,
        .member_ = 0,
        .block_ = 0,
        .bits_ = { .begin_ = 0, .end_ = progress.bit_offset_ },
        .bytes_ = { .begin_ = 0, .end_ = progress.decoded_bytes_ },
        .data_ = terminal };
      static_cast<void>(observer(event));
    }
    return status;
  }

  auto cancel() noexcept -> codec::step_result { return state_.cancel(); }

  // Keep the previous call's snapshot stable when advancing the stream.
  // cppcheck-suppress returnByReference
  [[nodiscard]] auto progress() const noexcept -> decode_progress { return state_.progress_; }
};
}// namespace dacoexec::detail::deflate
#endif
