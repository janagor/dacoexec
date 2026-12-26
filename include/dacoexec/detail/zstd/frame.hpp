//! Frame header fields. Single-segment headers derive the window from content size.
#ifndef DACOEXEC_DETAIL_ZSTD_FRAME_HPP
#define DACOEXEC_DETAIL_ZSTD_FRAME_HPP
#include <dacoexec/detail/zstd/wire.hpp>
#include <optional>

namespace dacoexec::detail::zstd {
struct limits
{
  std::uint64_t max_output_bytes_ = std::numeric_limits<std::uint64_t>::max();
  std::uint64_t max_input_bytes_ = std::numeric_limits<std::uint64_t>::max();
  std::size_t max_window_bytes_ = 8U << 20U;
  std::uint64_t max_metadata_bytes_ = 64ULL << 20U;
  std::uint64_t max_frames_ = std::numeric_limits<std::uint64_t>::max();
  std::uint64_t max_blocks_ = std::numeric_limits<std::uint64_t>::max();
};

struct frame
{
  std::optional<std::uint64_t> size_;
  std::uint64_t size_bit_{};
  std::uint64_t start_{};
  std::size_t window_{};
  std::size_t limit_{};
  unsigned dictionary_bytes_{};
  unsigned size_bytes_{};
  bool single_{};
  bool checksum_{};

  // NOLINTBEGIN(cppcoreguidelines-avoid-magic-numbers,readability-magic-numbers) RFC 8878 frame header layout.
  auto descriptor(unsigned flags) noexcept -> std::size_t
  {
    single_ = (flags & segment_flag) != 0;
    checksum_ = (flags & checksum_flag) != 0;
    auto const dictionary = flags & 3U;
    dictionary_bytes_ = dictionary == 3 ? 4U : dictionary;
    auto const length = flags >> 6U;
    size_bytes_ = length == 0 ? static_cast<unsigned>(single_) : (1U << length);
    return static_cast<unsigned>(!single_) + dictionary_bytes_ + size_bytes_;
  }

  auto parse(bytes data, std::uint64_t position, limits const &policy, std::uint64_t produced) noexcept -> status
  {
    std::uint64_t window = 0;
    auto const window_bit = position;
    if (!single_) {
      auto const window_descriptor = first(data);
      auto const base = std::uint64_t{ 1 } << (10U + (window_descriptor >> 3U));
      window = base + ((base / 8) * (window_descriptor & 7U));
      data = data.subspan(1);
      position += octet;
    }
    if (little(data.first(dictionary_bytes_)) != 0) {
      return status::fail({ errc::unsupported_coder, field::dictionary, position });
    }
    size_.reset();
    size_bit_ = position + (std::uint64_t{ dictionary_bytes_ } * octet);
    if (size_bytes_ != 0) {
      size_ = little(data.subspan(dictionary_bytes_)) + (size_bytes_ == 2 ? 256U : 0U);
      if (single_) { window = *size_; }
      if (*size_ > policy.max_output_bytes_ - produced) {
        return status::fail({ errc::output_limit_exceeded, field::plain_size, size_bit_ });
      }
    }
    if (window > policy.max_window_bytes_) {
      return status::fail({ errc::capacity_exceeded, field::window, single_ ? size_bit_ : window_bit });
    }
    start_ = produced;
    window_ = static_cast<std::size_t>(window);
    limit_ = std::min(max_block, window_);
    return status::success();
  }

  // NOLINTEND(cppcoreguidelines-avoid-magic-numbers,readability-magic-numbers)
};
}// namespace dacoexec::detail::zstd
#endif
