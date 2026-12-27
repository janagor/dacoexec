//! Block-local entropy stream access.
#ifndef DACOEXEC_DETAIL_ZSTD_REVERSE_BITS_HPP
#define DACOEXEC_DETAIL_ZSTD_REVERSE_BITS_HPP
#include <dacoexec/detail/fse/reverse.hpp>
#include <dacoexec/detail/zstd/wire.hpp>

namespace dacoexec::detail::zstd {
struct reverse_bits
{
  bytes data_;
  fse::reverse_stream stream_;
  std::uint64_t position_{};
  bool valid_{};

  auto open(bytes data, std::uint64_t base) noexcept -> status
  {
    data_ = data;
    position_ = base;
    auto const started = stream_.open(data, position_);
    valid_ = started.has_value();
    return started;
  }

  [[nodiscard]] auto remaining() const noexcept -> std::size_t { return stream_.remaining_; }

  // DFE1's reader accepts one FSE-sized field at a time. Split wide
  // offset/length extras, consuming their most significant chunk first.
  auto pop(unsigned width) noexcept -> unsigned
  {
    unsigned value = 0;
    while (width != 0 && valid_) {
      auto const part = std::min(width, fse::max_log);
      auto const read = stream_.pop(data_, part, position_);
      if (!read.has_value()) {
        valid_ = false;
        return 0;
      }
      value = (value << part) | *read.value_if();
      width -= part;
    }
    return value;
  }

  [[nodiscard]] auto finish() const noexcept -> status
  { return valid_ ? stream_.finish() : invalid(field::entropy_state); }
};
}// namespace dacoexec::detail::zstd
#endif
