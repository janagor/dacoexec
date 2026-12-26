//! Seekable TIFF index and selected-page decoder.
#ifndef DACOEXEC_TIFF_DECODER_HPP
#define DACOEXEC_TIFF_DECODER_HPP
#include <dacoexec/archive.hpp>// IWYU pragma: export
#include <dacoexec/detail/tiff/index.hpp>// IWYU pragma: export
#include <dacoexec/detail/tiff/payload.hpp>

namespace dacoexec::detail::tiff {
class reader
{
  enum class stage : std::uint8_t { ranges, fetch, payload, transform, drain };
  stage next_ = stage::ranges;
  codec::session state_{};
  codec::session child_{};
  record data_{};
  std::uint64_t input_limit_{};
  storage scratch_;
  storage band_;
  block block_{};
  block_range range_{};
  support::range_request read_{};
  std::array<std::byte, codec::step_slice> buffer_{};
  std::size_t used_{};
  std::size_t sent_{};
  unsigned logical_{};
  payload body_;
  transform transform_{};

  void begin() noexcept
  {
    block_ = data_.shape_.at(logical_, data_.spec_);
    range_.begin(data_, block_);
    next_ = stage::ranges;
  }

  auto request() noexcept -> outcome
  {
    auto const taken = child_.progress_.input_bytes_;
    read_ = { .offset_ = range_.offset_ + taken,
      .size_ = static_cast<std::size_t>(std::min<std::uint64_t>(range_.size_ - taken, buffer_.size())) };
    used_ = 0;
    next_ = stage::fetch;
    return more();
  }

  auto ranges(archive::range_source auto &source) noexcept -> outcome
  {
    auto const ready = range_.advance(source, data_, block_);
    if (auto const *bad = ready.error_if()) { return outcome::fail(*bad); }
    if (!*ready.value_if()) { return more(); }
    if (range_.size_ > input_limit_ - state_.progress_.input_bytes_) {
      return outcome::fail({ errc::input_limit_exceeded, field::input });
    }
    auto const start = body_.start(scratch_.first(block_.size_), data_.shape_.block_stride_);
    if (auto const *bad = start.error_if()) { return outcome::fail(*bad); }
    child_.reset();
    return request();
  }

  auto fetch(archive::range_source auto &source) noexcept -> outcome
  {
    auto const ready = read_.advance(source, data_.extent_, buffer_);
    if (auto const *bad = ready.error_if()) { return outcome::fail(*bad); }
    if (*ready.value_if()) { next_ = stage::payload; }
    return more();
  }

  auto payload_step() noexcept -> outcome
  {
    auto const input = bytes(buffer_).first(read_.size_).subspan(used_);
    auto const final = input.size() == range_.size_ - child_.progress_.input_bytes_;
    auto const started = child_.begin(input.size(), final, 1);
    if (auto const *bad = started.error_if()) { return outcome::fail(*bad); }
    codec::step_io pages{ .state_ = child_, .input_ = input, .output_ = {} };
    auto const step = body_.advance(data_.spec_.compression_, pages);
    auto const consumed = child_.progress_.consumed_;
    used_ += consumed;
    auto &progress = state_.progress_;
    progress.consumed_ += consumed;
    progress.input_bytes_ += consumed;
    auto const moved = codec::advance_bytes_as_bits(progress.bit_offset_, consumed);
    if (auto const *bad = moved.error_if()) { return outcome::fail(*bad); }
    if (auto const *bad = step.error_if()) {
      auto error = *bad;
      if (error.has_offset_) {
        if (range_.offset_ > (maximum - error.bit_offset_) / octet) {
          return outcome::fail({ error.code_, error.field_ });
        }
        error.bit_offset_ += range_.offset_ * octet;
      }
      return outcome::fail(error);
    }
    if (*step.value_if() == step_status::need_input) { return request(); }
    if (*step.value_if() == step_status::done) {
      if (child_.progress_.input_bytes_ != range_.size_) {
        return outcome::fail({ errc::invalid_payload, field::payload_size });
      }
      transform_ = {};
      next_ = stage::transform;
    }
    return more();
  }

  auto convert() noexcept -> outcome
  {
    auto const &shape = data_.shape_;
    auto const height = std::min(block_.rows_, data_.spec_.layout_.height_ - block_.top_);
    band_ = scratch_.subspan(shape.block_size_, shape.image_.row_bytes_ * height);
    if (!transform_.advance<false>(data_, block_, scratch_.first(block_.size_), band_)) { return more(); }
    auto &progress = state_.progress_;
    ++progress.blocks_;
    ++logical_;
    if (logical_ % (shape.across_ * shape.planes_) != 0) {
      begin();
      return more();
    }
    progress.decoded_bytes_ += band_.size();
    if (compressed(data_.spec_.compression_)) { progress.verified_bytes_ = progress.decoded_bytes_; }
    sent_ = 0;
    next_ = stage::drain;
    return more();
  }

  auto drain(codec::step_io &pages) noexcept -> outcome
  {
    if (pages.output_.empty()) { return outcome::success(step_status::need_output); }
    auto const count = pages.drain(band_.subspan(sent_));
    if (auto const *bad = count.error_if()) { return outcome::fail(*bad); }
    sent_ += *count.value_if();
    if (sent_ != band_.size()) { return more(); }
    if (logical_ == data_.shape_.count_) {
      state_.progress_.frames_ = 1;
      return outcome::success(step_status::done);
    }
    begin();
    return more();
  }

  auto advance(archive::range_source auto &source, codec::step_io &pages) noexcept -> outcome
  {
    switch (next_) {
    case stage::ranges:
      return ranges(source);
    case stage::fetch:
      return fetch(source);
    case stage::payload:
      return payload_step();
    case stage::transform:
      return convert();
    case stage::drain:
      return drain(pages);
    }
    return outcome::fail({ errc::invalid_state, field::session });
  }

public:
  auto reset(dacoexec::tiff::page const &page, limits policy, storage workspace) noexcept -> status
  {
    state_ = {};
    data_ = page.data_;
    if (data_.shape_.count_ == 0 || policy.max_pages_ > page_capacity) {
      return status::fail({ errc::invalid_argument, field::limits });
    }
    if (data_.extent_ > policy.max_input_bytes_) { return status::fail({ errc::input_limit_exceeded, field::input }); }
    if (data_.index_ >= policy.max_pages_ || data_.tags_ > policy.max_tags_
        || data_.metadata_ > policy.max_metadata_bytes_) {
      return status::fail({ errc::capacity_exceeded, field::extra });
    }
    auto const measured = measure(data_.spec_, policy, data_.shape_);
    if (!measured.has_value()) { return measured; }
    if (workspace.size() < data_.shape_.workspace_) {
      return status::fail({ errc::capacity_exceeded, field::workspace });
    }
    scratch_ = workspace.first(data_.shape_.workspace_);
    input_limit_ = policy.max_input_bytes_;
    logical_ = 0;
    state_.reset();
    state_.progress_.reserved_bytes_ = page.pixel_bytes();
    begin();
    return status::success();
  }

  auto step(archive::range_source auto &source, storage output, work_quota work) noexcept -> outcome
  {
    auto const started = state_.begin(0, false, work);
    if (auto const *bad = started.error_if()) { return outcome::fail(*bad); }
    codec::step_io pages{ .state_ = state_, .input_ = {}, .output_ = output };
    while (work-- != 0) {
      auto const advanced = advance(source, pages);
      if (!advanced.has_value() || *advanced.value_if() != step_status::yielded) { return state_.finish(advanced); }
    }
    return more();
  }

  auto cancel() noexcept -> outcome { return state_.cancel(); }

  // cppcheck-suppress returnByReference
  [[nodiscard]] auto progress() const noexcept -> decode_progress { return state_.progress_; }
};
}// namespace dacoexec::detail::tiff

namespace dacoexec::tiff {
inline constexpr unsigned decoder_revision = 1;
using decoder = detail::tiff::reader;
}// namespace dacoexec::tiff
#endif
