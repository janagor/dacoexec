//! An unpublished plaintext block. Reserve a complete operation before expansion.
#ifndef DACOEXEC_DETAIL_LZ_EXPANSION_HPP
#define DACOEXEC_DETAIL_LZ_EXPANSION_HPP
#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <dacoexec/decoder.hpp>
#include <dacoexec/detail/codec/step.hpp>
#include <dacoexec/result.hpp>
#include <span>

namespace dacoexec::detail::lz {
// Logical history starts at oldest_, wrapping at the end of the borrowed ring.
struct dictionary
{
  std::span<std::byte const> bytes_;
  std::size_t oldest_ = 0;

  [[nodiscard]] auto behind(std::size_t distance) const noexcept -> std::byte
  {
    auto const index = distance <= oldest_ ? oldest_ - distance : bytes_.size() - (distance - oldest_);
    return bytes_.subspan(index).front();
  }
};

struct expansion
{
  std::span<std::byte> bytes_;
  std::size_t produced_ = 0;
  std::size_t remaining_ = 0;
  std::size_t distance_ = 0;
  std::size_t drained_ = 0;
  dictionary history_{};

  [[nodiscard]] auto available() const noexcept -> std::size_t { return bytes_.size() - produced_; }

  // NOLINTNEXTLINE(bugprone-easily-swappable-parameters) Length and optional backward distance follow LZ token order.
  auto reserve(decode_progress &progress, std::size_t length, std::size_t distance = 0) noexcept -> void
  {
    remaining_ = length;
    distance_ = distance;
    progress.reserved_bytes_ += length;
  }

  auto expand(codec::step_io &pages) noexcept -> result<void>
  {
    auto count = std::min(remaining_, codec::step_slice);
    if (distance_ == 0) {
      count = std::min(count, pages.input_.size());
      auto const part = pages.input_.first(count);
      auto const moved = pages.consume(count);
      if (!moved.has_value()) { return moved; }
      std::ranges::copy(part, bytes_.subspan(produced_).begin());
    } else {
      // Read forward. The tail of a match may refer to its own prefix.
      for (auto index = produced_; index < produced_ + count; ++index) {
        bytes_.subspan(index).front() =
          distance_ > index ? history_.behind(distance_ - index) : bytes_.subspan(index - distance_).front();
      }
    }
    remaining_ -= count;
    produced_ += count;
    pages.state_.progress_.decoded_bytes_ += count;
    return result<void>::success();
  }

  [[nodiscard]] auto copying() const noexcept -> bool { return remaining_ != 0 && distance_ != 0; }

  auto drain(codec::step_io &pages) noexcept -> codec::step_result
  {
    if (pages.output_.empty()) { return codec::step_result::success(step_status::need_output); }
    auto const written = pages.drain(bytes_.first(produced_).subspan(drained_));
    if (auto const *error = written.error_if()) { return codec::step_result::fail(*error); }
    drained_ += *written.value_if();
    return codec::step_result::success(step_status::yielded);
  }
};
}// namespace dacoexec::detail::lz
#endif
