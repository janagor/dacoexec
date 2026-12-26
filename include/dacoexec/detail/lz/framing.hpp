//! Shared incremental fields and payload boundaries for LZ streams.
#ifndef DACOEXEC_DETAIL_LZ_FRAMING_HPP
#define DACOEXEC_DETAIL_LZ_FRAMING_HPP
#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <dacoexec/detail/codec/step.hpp>
#include <dacoexec/detail/lz/decoder.hpp>
#include <dacoexec/detail/lz/expansion.hpp>
#include <dacoexec/result.hpp>
#include <span>

namespace dacoexec::detail::lz {
template<std::size_t maximum> struct header_bytes
{
  std::array<std::byte, maximum> bytes_{};
  std::size_t filled_ = 0;
  std::uint64_t position_ = 0;

  auto take(codec::step_io &pages, std::size_t size) noexcept -> result<void>
  {
    if (filled_ == 0) { position_ = pages.state_.progress_.bit_offset_; }
    auto const count = std::min(size - filled_, pages.input_.size());
    auto const part = pages.input_.first(count);
    auto const moved = pages.consume(count);
    if (!moved.has_value()) { return moved; }
    std::ranges::copy(part, std::span(bytes_).subspan(filled_).begin());
    filled_ += count;
    return result<void>::success();
  }
};

template<class Parser> struct payload
{
  Parser parser_{};
  expansion plain_{};
  std::size_t left_ = 0;
  bool stored_ = false;

  [[nodiscard]] auto finished() const noexcept -> bool { return left_ == 0 && !plain_.copying(); }

  auto advance(codec::step_io &pages) noexcept -> result<void>
  {
    auto const offered = pages.input_;
    auto const size = std::min(offered.size(), left_);
    pages.input_ = offered.first(size);
    auto const status = stored_ ? plain_.expand(pages) : parser_.advance(pages, plain_);
    auto const count = size - pages.input_.size();
    left_ -= count;
    pages.input_ = offered.subspan(count);
    return status;
  }

  [[nodiscard]] auto finish(std::uint64_t position) const noexcept -> result<void>
  { return stored_ ? result<void>::success() : parser_.finish(plain_, position); }
};

inline auto transition(result<void> status) noexcept -> outcome
{
  if (auto const *error = status.error_if()) { return outcome::fail(*error); }
  return outcome::success(step_status::yielded);
}
}// namespace dacoexec::detail::lz
#endif
