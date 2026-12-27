//! Strict forward-only TAR, optionally inside gzip or bzip2.
#ifndef DACOEXEC_TAR_DECODER_HPP
#define DACOEXEC_TAR_DECODER_HPP
#include <dacoexec/archive.hpp>// IWYU pragma: export
#include <dacoexec/bzip2/decoder.hpp>
#include <dacoexec/detail/tar/reader.hpp>
#include <dacoexec/detail/tar/wire.hpp>// IWYU pragma: export
#include <dacoexec/gzip/decoder.hpp>

namespace dacoexec::detail::tar {
template<class Outer> class unpack
{
  Outer outer_;
  reader tar_;
  codec::session inner_{};
  std::array<std::byte, codec::step_slice> page_{};
  std::size_t begin_{};
  std::size_t end_{};
  bool closed_{};
  std::optional<failure> inner_error_;
  std::optional<failure> outer_error_;

public:
  static constexpr auto workspace_size() noexcept -> std::size_t
  {
    if constexpr (requires { Outer::workspace_size(); }) { return Outer::workspace_size(); }
    return 0;
  }

  auto reset(limits policy, std::optional<std::uint64_t> selected, std::span<std::byte> scratch) noexcept
    -> result<void>
  {
    begin_ = end_ = 0;
    closed_ = false;
    outer_error_.reset();
    inner_error_.reset();
    inner_.reset();
    tar_.reset(policy, selected);
    if constexpr (requires { Outer::workspace_size(); }) {
      return outer_.reset({ .max_output_bytes_ = policy.max_archive_bytes_ }, scratch);
    } else {
      return outer_.reset({ .max_output_bytes_ = policy.max_archive_bytes_ });
    }
  }

  [[nodiscard]] auto current() const noexcept -> archive::entry { return tar_.current(); }

  [[nodiscard]] auto tar_error() const noexcept -> std::optional<failure> { return inner_error_; }

  auto advance(codec::step_io &pages) noexcept -> outcome
  {
    auto &progress = pages.state_.progress_;
    if (begin_ == end_ && !closed_) {
      if (outer_error_) { return outcome::fail(*outer_error_); }
      auto const status = outer_.step(pages.input_, pages.state_.final_, page_, 1);
      auto const physical = outer_.progress();
      auto const taken = pages.consume(physical.consumed_, false);
      if (auto const *error = taken.error_if()) { return outcome::fail(*error); }
      progress.bit_offset_ = physical.bit_offset_;
      begin_ = 0;
      end_ = physical.written_;
      if (auto const *error = status.error_if()) {
        if (end_ == 0U) { return outcome::fail(*error); }
        outer_error_ = *error;
      } else {
        closed_ = *status.value_if() == step_status::done;
        if ((end_ == 0U) && *status.value_if() == step_status::need_input) {
          return outcome::success(tar::status::need_input);
        }
      }
      return more();
    }
    inner_.clear_call();
    inner_.final_ = closed_;
    inner_.final_bytes_ = end_ - begin_;
    codec::step_io next{
      .state_ = inner_, .input_ = std::span(page_).subspan(begin_, end_ - begin_), .output_ = pages.output_
    };
    auto const step = tar_.advance(next);
    auto const &sub = inner_.progress_;
    begin_ += sub.consumed_;
    pages.output_ = next.output_;
    progress.written_ += sub.written_;
    progress.reserved_bytes_ = sub.reserved_bytes_;
    progress.decoded_bytes_ = sub.decoded_bytes_;
    progress.delivered_bytes_ = sub.delivered_bytes_;
    progress.verified_bytes_ = sub.verified_bytes_;
    progress.members_ = sub.members_;
    if (auto const *error = step.error_if()) {
      inner_error_ = *error;
      return outcome::fail({ error->code_, error->field_ });
    }
    return step;
  }
};

template<class Engine> class session
{
  codec::session state_{};
  Engine engine_;
  std::uint64_t input_limit_{};

public:
  [[nodiscard]] static constexpr auto workspace_size() noexcept -> std::size_t
  {
    if constexpr (requires { Engine::workspace_size(); }) { return Engine::workspace_size(); }
    return 0;
  }

  auto reset(limits policy = {}, std::optional<std::uint64_t> selected = {}, std::span<std::byte> scratch = {}) noexcept
    -> result<void>
  {
    state_ = {};
    input_limit_ = policy.max_input_bytes_;
    if constexpr (requires { engine_.reset(policy, selected, scratch); }) {
      auto const started = engine_.reset(policy, selected, scratch);
      if (!started.has_value()) { return started; }
    } else {
      input_limit_ = std::min(input_limit_, policy.max_archive_bytes_);
      engine_.reset(policy, selected);
    }
    state_.reset();
    return result<void>::success();
  }

  auto step(std::span<std::byte const> input, bool final, std::span<std::byte> output, work_quota work) noexcept
    -> outcome
  {
    auto const started = state_.begin(input.size(), final, work);
    if (auto const *error = started.error_if()) { return outcome::fail(*error); }
    auto const available = input_limit_ - state_.progress_.input_bytes_;
    auto const limited = input.size() > available;
    if (limited) {
      input = input.first(static_cast<std::size_t>(available));
      state_.final_ = false;
    }
    codec::step_io pages{ .state_ = state_, .input_ = input, .output_ = output };
    auto next = more();
    while (work-- != 0) {
      next = engine_.advance(pages);
      if (!next.has_value() || *next.value_if() != status::yielded) { break; }
    }
    state_.final_ = final;
    if (limited && next.has_value() && *next.value_if() == status::need_input) {
      next = outcome::fail({ errc::input_limit_exceeded, field::input });
    }
    state_.progress_.complete_ = next.has_value() && *next.value_if() == status::done;
    state_.active_ = next.has_value() && !state_.progress_.complete_;
    return next;
  }

  auto cancel() noexcept -> outcome
  {
    auto const stop = state_.cancel();
    if (auto const *error = stop.error_if()) { return outcome::fail(*error); }
    return outcome::success(status::cancelled);
  }

  [[nodiscard]] auto current() const noexcept -> archive::entry { return engine_.current(); }

  [[nodiscard]] auto progress() const noexcept -> decode_progress { return state_.progress_; }

  [[nodiscard]] auto tar_error() const noexcept -> std::optional<failure>
  {
    if constexpr (requires { engine_.tar_error(); }) { return engine_.tar_error(); }
    return std::nullopt;
  }
};
}// namespace dacoexec::detail::tar

namespace dacoexec::tar {
inline constexpr unsigned decoder_revision = 1;
using decoder = detail::tar::session<detail::tar::reader>;
using gzip_decoder = detail::tar::session<detail::tar::unpack<gzip::decoder>>;
using bzip2_decoder = detail::tar::session<detail::tar::unpack<bzip2::decoder>>;
}// namespace dacoexec::tar
#endif
