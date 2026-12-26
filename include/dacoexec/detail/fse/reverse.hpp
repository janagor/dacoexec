//! Reverse standalone FSE bit fields. Wire positions and work progress differ.
#ifndef DACOEXEC_FSE_REVERSE_HPP
#define DACOEXEC_FSE_REVERSE_HPP
#include <cstddef>
#include <cstdint>
#include <dacoexec/detail/codec/count.hpp>
#include <dacoexec/detail/fse/count_reader.hpp>
#include <dacoexec/detail/fse/table.hpp>
#include <dacoexec/result.hpp>
#include <span>

namespace dacoexec::detail::fse {
struct reverse_stream
{
  std::uint64_t start_ = 0;
  std::size_t remaining_ = 0;

  // 'position' advances in decoding order. Each diagnostic instead uses
  // the field's location in the original LSB-first byte stream.
  auto open(std::span<std::byte const> bytes, std::uint64_t &position) noexcept -> result<void>
  {
    start_ = position;
    auto end = start_;
    auto const checked = codec::advance_bytes_as_bits(end, bytes.size());
    if (!checked.has_value()) { return checked; }
    if (bytes.empty()) { return result<void>::fail({ errc::invalid_payload, field::entropy_state, start_ }); }
    auto const last = std::to_integer<unsigned>(bytes.back());
    if (last == 0) { return result<void>::fail({ errc::invalid_payload, field::entropy_state, end - octet }); }
    remaining_ = ((bytes.size() - 1) * octet) + floor_log(last);
    position = end - remaining_;
    return result<void>::success();
  }

  auto pop(std::span<std::byte const> bytes, unsigned width, std::uint64_t &position) noexcept -> result<unsigned>
  {
    using outcome = result<unsigned>;
    if (width > remaining_) { return outcome::fail({ errc::invalid_payload, field::entropy_state, start_ }); }
    auto const value = read_field(remaining_ - width, bytes, width);
    if (!value) { return outcome::fail({ errc::invalid_payload, field::entropy_state, start_ }); }
    remaining_ -= width;
    position += width;
    return outcome::success(*value);
  }

  [[nodiscard]] auto offset() const noexcept -> std::uint64_t { return start_ + remaining_; }

  [[nodiscard]] auto finish() const noexcept -> result<void>
  {
    if (remaining_ != 0) { return result<void>::fail({ errc::invalid_payload, field::entropy_state, start_ }); }
    return result<void>::success();
  }
};
}// namespace dacoexec::detail::fse
#endif
