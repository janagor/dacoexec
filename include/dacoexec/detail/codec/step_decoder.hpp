//! Shared incremental block and stream protocol.
#ifndef DACOEXEC_DETAIL_CODEC_STEP_DECODER_HPP
#define DACOEXEC_DETAIL_CODEC_STEP_DECODER_HPP
#include <cstddef>
#include <dacoexec/decoder.hpp>
#include <dacoexec/detail/codec/step.hpp>
#include <dacoexec/result.hpp>
#include <span>

namespace dacoexec::detail::codec {

template<class Engine> class step_decoder
{
  using outcome = step_result;
  session state_{};
  Engine engine_{};

public:
  using limits_type = Engine::limits_type;
  step_decoder() = default;
  step_decoder(step_decoder const &) = delete;
  auto operator=(step_decoder const &) -> step_decoder & = delete;
  step_decoder(step_decoder &&) = delete;
  auto operator=(step_decoder &&) -> step_decoder & = delete;
  ~step_decoder() = default;

  [[nodiscard]] static constexpr auto workspace_size(limits_type options = {}) noexcept -> std::size_t
  { return Engine::workspace_size(options); }

  auto reset(limits_type options, std::span<std::byte> workspace) noexcept -> result<void>
  {
    state_ = {};
    engine_ = {};
    auto const status = engine_.start(options, workspace);
    if (status.has_value()) { state_.reset(); }
    return status;
  }

  auto step(std::span<std::byte const> input, bool final, std::span<std::byte> output, work_quota work) noexcept
    -> outcome
  {
    auto const started = state_.begin(input.size(), final, work);
    if (auto const *error = started.error_if()) {
      engine_ = {};
      return outcome::fail(*error);
    }
    step_io pages{ .state_ = state_, .input_ = input, .output_ = output };
    while (work-- != 0) {
      auto const status = engine_.advance(pages);
      if (auto const *value = status.value_if(); value != nullptr && *value == step_status::yielded) { continue; }
      static_cast<void>(state_.finish(status));
      if (!state_.active_) { engine_ = {}; }
      return status;
    }
    return outcome::success(step_status::yielded);
  }

  [[nodiscard]] auto progress() const noexcept -> decode_progress { return state_.progress_; }

  auto cancel() noexcept -> outcome
  {
    engine_ = {};
    return state_.cancel();
  }
};
}// namespace dacoexec::detail::codec
#endif
