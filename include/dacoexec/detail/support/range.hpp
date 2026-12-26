//! Bounded absolute reads. One callback per advance, including short reads.
#ifndef DACOEXEC_DETAIL_SUPPORT_RANGE_HPP
#define DACOEXEC_DETAIL_SUPPORT_RANGE_HPP
#include <algorithm>
#include <cstdint>
#include <dacoexec/archive.hpp>
#include <dacoexec/detail/codec/step.hpp>
#include <dacoexec/detail/support/byte.hpp>
#include <dacoexec/result.hpp>
#include <limits>
#include <span>

namespace dacoexec::detail::support {
constexpr auto contains_range(std::uint64_t extent, std::uint64_t offset, std::uint64_t length) noexcept -> bool
{ return offset <= extent && length <= extent - offset; }

constexpr auto at_byte(errc code, field what, std::uint64_t offset) noexcept -> failure
{
  if (offset > std::numeric_limits<std::uint64_t>::max() / bits_per_byte) { return { code, what }; }
  return { code, what, offset * bits_per_byte };
}

struct range_request
{
  std::uint64_t offset_{};
  std::size_t size_{};
  std::size_t filled_{};

  // File and fragmented sources can mutate their position state.
  // cppcheck-suppress constParameterReference
  auto advance(archive::range_source auto &source, std::uint64_t extent, std::span<std::byte> storage) noexcept
    -> result<bool>
  {
    if (filled_ > size_ || size_ > storage.size() || !contains_range(extent, offset_, size_)) {
      return result<bool>::fail(at_byte(errc::truncated_archive, field::input, offset_));
    }
    if (filled_ == size_) { return result<bool>::success(true); }
    auto const count = std::min(size_ - filled_, codec::step_slice);
    auto const position = offset_ + filled_;
    auto page = storage.subspan(filled_, count);
    auto const read = source(position, page);
    if (read.failed_) { return result<bool>::fail(at_byte(errc::io_error, field::input, position)); }
    if (read.count_ > count || (!read.final_ && read.count_ == 0)) {
      return result<bool>::fail(at_byte(errc::invalid_argument, field::input, position));
    }
    filled_ += read.count_;
    if (read.final_ && position + read.count_ != extent) {
      return result<bool>::fail(at_byte(errc::truncated_archive, field::input, position + read.count_));
    }
    return result<bool>::success(filled_ == size_);
  }
};
}// namespace dacoexec::detail::support
#endif
