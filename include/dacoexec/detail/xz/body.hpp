//! Bridge one LZMA2 step and one bounded inverse filter page at a time.
#ifndef DACOEXEC_DETAIL_XZ_BODY_HPP
#define DACOEXEC_DETAIL_XZ_BODY_HPP
#include <dacoexec/detail/xz/wire.hpp>
#include <dacoexec/lzma2_decoder.hpp>

namespace dacoexec::detail::xz {
class body
{
  using outcome = codec::step_result;
  codec::session state_{};
  lzma2::input_stream stream_{};
  std::uint64_t output_start_{};
  pipeline pipeline_{};
  std::array<std::byte, codec::step_slice + word> page_{};
  std::size_t pending_{};
  std::size_t delivered_{};
  std::size_t residual_{};
  std::optional<failure> error_;
  check id_{};

  auto drain(codec::step_io &pages) noexcept -> outcome
  {
    if (pages.output_.empty()) { return outcome::success(step_status::need_output); }
    auto const moved = pages.drain(bytes(page_).subspan(delivered_, pending_ - delivered_));
    if (auto const *error = moved.error_if()) { return outcome::fail(*error); }
    delivered_ += *moved.value_if();
    return outcome::success(step_status::yielded);
  }

  void transform(std::size_t added, bool last, decode_progress &progress) noexcept
  {
    auto const page = std::span(page_);
    pipeline_.delta(page.subspan(residual_, added), true);
    auto const used = residual_ + added;
    residual_ = last || info_.filters_.branch_ == bcj::none ? 0 : used % word;
    pending_ = used - residual_;
    delivered_ = 0;
    auto const plain = page.first(pending_);
    pipeline_.branch(plain, true);
    checksum_ = extend(id_, checksum_, plain);
    progress.decoded_bytes_ += pending_;
  }

  [[nodiscard]] auto validate() const noexcept -> status
  {
    if (info_.packed_.size_ != lzma::unknown && packed() != info_.packed_.size_) {
      return status::fail({ errc::invalid_frame, field::payload_size, info_.packed_.position_ });
    }
    if (info_.plain_.size_ != lzma::unknown && plain() != info_.plain_.size_) {
      return status::fail({ errc::invalid_frame, field::plain_size, info_.plain_.position_ });
    }
    return status::success();
  }

public:
  block info_{};
  std::uint64_t checksum_{};

  [[nodiscard]] auto packed() const noexcept -> std::uint64_t { return state_.progress_.input_bytes_; }

  [[nodiscard]] auto plain() const noexcept -> std::uint64_t { return state_.progress_.decoded_bytes_; }

  [[nodiscard]] auto chunks() const noexcept -> std::uint64_t { return state_.progress_.blocks_; }

  auto start(check identifier, limits policy, std::span<std::byte> workspace, decode_progress const &progress) noexcept
    -> status
  {
    id_ = identifier;
    output_start_ = progress.decoded_bytes_;
    // XZ 2.1 permits applying the 63-bit plaintext bound to the entire file.
    auto const available = std::min(max_vli, policy.max_output_bytes_) - output_start_;
    if (info_.plain_.size_ != lzma::unknown && info_.plain_.size_ > available) {
      return status::fail({ errc::output_limit_exceeded, field::plain_size, info_.plain_.position_ });
    }
    if (info_.dictionary_ > policy.max_dictionary_bytes_) {
      return status::fail({ errc::capacity_exceeded, field::dictionary });
    }
    pipeline_.chain_ = info_.filters_;
    state_.reset();
    state_.progress_.bit_offset_ = progress.bit_offset_;
    return stream_.start({ .max_output_bytes_ = std::min(available, info_.plain_.size_),
                           .max_input_bytes_ = policy.max_input_bytes_ - progress.input_bytes_,
                           .max_chunks_ = policy.max_chunks_,
                           .dictionary_size_ = info_.dictionary_ },
      workspace);
  }

  auto advance(codec::step_io &pages) noexcept -> outcome
  {
    if (delivered_ < pending_) { return drain(pages); }
    if (error_) { return outcome::fail(*error_); }
    if (state_.progress_.complete_) { return outcome::success(step_status::done); }
    auto const remaining = info_.packed_.size_ - packed();
    auto const count = static_cast<std::size_t>(std::min<std::uint64_t>(remaining, pages.input_.size()));
    auto const page = std::span(page_);
    // The branch filter may need up to three bytes from the previous page.
    for (std::size_t index = 0; index < residual_; ++index) { page_.at(index) = page_.at(pending_ + index); }
    pending_ = 0;
    delivered_ = 0;
    state_.clear_call();
    state_.final_ = pages.state_.final_ || remaining == count;
    state_.final_bytes_ = count;
    codec::step_io child{
      .state_ = state_, .input_ = pages.input_.first(count), .output_ = page.subspan(residual_, codec::step_slice)
    };
    auto const status = stream_.advance(child, true);
    auto &local = state_.progress_;
    auto &progress = pages.state_.progress_;
    auto const moved = pages.consume(local.consumed_);
    if (!moved.has_value()) { return lz::transition(moved); }
    progress.reserved_bytes_ = output_start_ + local.reserved_bytes_;
    if (auto const *error = status.error_if()) {
      if (error->code_ == errc::truncated_input && packed() == info_.packed_.size_) {
        error_ = failure{ errc::invalid_frame, field::payload_size, info_.packed_.position_ };
      } else if (error->code_ == errc::output_limit_exceeded && info_.plain_.size_ != lzma::unknown) {
        error_ = failure{ errc::invalid_frame, field::plain_size, info_.plain_.position_ };
      } else {
        error_ = *error;
      }
    } else {
      if (*status.value_if() == step_status::need_input) { return status; }
      local.complete_ = *status.value_if() == step_status::done;
      if (local.complete_) {
        auto const sizes = validate();
        if (auto const *bad = sizes.error_if()) { error_ = *bad; }
      }
    }
    // Deliver any accepted prefix before surfacing a late entropy failure.
    transform(local.written_, local.complete_, progress);
    return outcome::success(step_status::yielded);
  }
};
}// namespace dacoexec::detail::xz
#endif
