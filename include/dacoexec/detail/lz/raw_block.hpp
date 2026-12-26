//! One exact input boundary. Keep plaintext private until structural completion.
#ifndef DACOEXEC_DETAIL_LZ_RAW_BLOCK_HPP
#define DACOEXEC_DETAIL_LZ_RAW_BLOCK_HPP
#include <algorithm>
#include <cstddef>
#include <dacoexec/detail/codec/step.hpp>
#include <dacoexec/detail/lz/expansion.hpp>
#include <dacoexec/result.hpp>
#include <limits>
#include <span>

namespace dacoexec::detail::lz {
inline constexpr std::size_t default_block_size = 16U << 20U;

struct block_limits
{
  std::size_t max_input_bytes_ = 2 * default_block_size;
  std::size_t max_output_bytes_ = default_block_size;
  std::size_t max_block_size_ = default_block_size;

  [[nodiscard]] constexpr auto capacity() const noexcept -> std::size_t
  { return std::min(max_output_bytes_, max_block_size_); }
};

template<class Parser, class Limits> struct raw_block
{
  using limits_type = Limits;
  Parser parser_{};
  expansion plain_{};
  std::size_t limit_ = 0;

  [[nodiscard]] static constexpr auto checked_size(Limits options) noexcept -> result<std::size_t>
  {
    auto const size = options.capacity();
    if (size > options.max_output_bytes_) {
      return result<std::size_t>::fail({ errc::output_limit_exceeded, field::limits });
    }
    if (size > static_cast<std::size_t>(std::numeric_limits<std::ptrdiff_t>::max())) {
      return result<std::size_t>::fail({ errc::numeric_overflow, field::limits });
    }
    return result<std::size_t>::success(size);
  }

  [[nodiscard]] static constexpr auto workspace_size(Limits options) noexcept -> std::size_t
  {
    auto const size = checked_size(options);
    return size.has_value() ? *size.value_if() : 0;
  }

  auto start(Limits options, std::span<std::byte> workspace) noexcept -> result<void>
  {
    auto const checked = checked_size(options);
    if (auto const *error = checked.error_if()) { return result<void>::fail(*error); }
    auto const size = *checked.value_if();
    if (workspace.size() < size) { return result<void>::fail({ errc::capacity_exceeded, field::workspace }); }
    plain_.bytes_ = workspace.first(size);
    limit_ = options.max_input_bytes_;
    return result<void>::success();
  }

  auto advance(codec::step_io &pages) noexcept -> codec::step_result
  {
    auto &progress = pages.state_.progress_;
    if (progress.blocks_ != 0) {
      if (plain_.drained_ == plain_.produced_) { return codec::step_result::success(step_status::done); }
      return plain_.drain(pages);
    }
    if (pages.input_.empty() && !plain_.copying()) {
      if (!pages.state_.final_) { return codec::step_result::success(step_status::need_input); }
      auto const status = parser_.finish(plain_, progress.bit_offset_);
      if (auto const *error = status.error_if()) { return codec::step_result::fail(*error); }
      ++progress.blocks_;
    } else {
      if (limit_ == 0 && !plain_.copying()) {
        return codec::step_result::fail({ errc::capacity_exceeded, field::input, progress.bit_offset_ });
      }
      auto const size = std::min(limit_, pages.input_.size());
      auto const offered = pages.input_;
      pages.input_ = pages.input_.first(size);
      auto const status = parser_.advance(pages, plain_);
      if (auto const *error = status.error_if()) { return codec::step_result::fail(*error); }
      auto const used = size - pages.input_.size();
      limit_ -= used;
      pages.input_ = offered.subspan(used);
    }
    return codec::step_result::success(step_status::yielded);
  }
};
}// namespace dacoexec::detail::lz
#endif
