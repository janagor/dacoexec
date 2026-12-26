//! A caller-owned sliding dictionary. Retain the ring across block boundaries.
#ifndef DACOEXEC_DETAIL_LZ_HISTORY_HPP
#define DACOEXEC_DETAIL_LZ_HISTORY_HPP
#include <dacoexec/detail/lz/expansion.hpp>

namespace dacoexec::detail::lz {
class history
{
  std::span<std::byte> ring_;
  std::size_t head_{};
  std::size_t available_{};

public:
  void reset(std::span<std::byte> storage) noexcept
  {
    ring_ = storage;
    available_ = 0;
    head_ = 0;
  }

  [[nodiscard]] auto available() const noexcept -> std::size_t { return available_; }

  [[nodiscard]] auto contains(std::size_t distance) const noexcept -> bool
  { return distance != 0 && distance <= available_; }

  // The caller has checked contains(distance).
  [[nodiscard]] auto behind(std::size_t distance) const noexcept -> std::byte
  { return dictionary{ .bytes_ = ring_, .oldest_ = head_ }.behind(distance); }

  void push(std::byte value) noexcept
  {
    if (ring_.empty()) { return; }
    ring_.subspan(head_).front() = value;
    if (++head_ == ring_.size()) { head_ = 0; }
    if (available_ < ring_.size()) { ++available_; }
  }

  auto copy(std::size_t distance, std::span<std::byte> output) noexcept -> result<void>
  {
    if (!contains(distance)) { return result<void>::fail({ errc::invalid_payload, field::match_distance }); }
    for (auto &value : output) {
      value = behind(distance);
      push(value);
    }
    return result<void>::success();
  }
};
}// namespace dacoexec::detail::lz
#endif
