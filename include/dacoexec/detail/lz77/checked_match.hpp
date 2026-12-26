//! Frame-local overlap copies into caller-owned plaintext.
#ifndef DACOEXEC_LZ77_CHECKED_MATCH_HPP
#define DACOEXEC_LZ77_CHECKED_MATCH_HPP
#include <cstddef>
#include <cstdint>
#include <dacoexec/detail/lz77/window.hpp>
#include <dacoexec/errc.hpp>
#include <dacoexec/result.hpp>
#include <span>

namespace dacoexec::detail::lz77 {
struct match_fields
{
  std::size_t distance_;
  std::size_t length_;
  std::uint64_t distance_bit_;
  std::uint64_t length_bit_;
};

// The frame's plaintext already contains the history. Check both fields
// before copying, then expose each new byte to overlapping matches.
template<std::size_t window, std::size_t longest>
auto expand_match(std::span<std::byte> scratch, std::size_t &produced, match_fields match) noexcept -> result<void>
{
  if (match.distance_ == 0 || match.distance_ > window || match.distance_ > produced) {
    return result<void>::fail({ errc::invalid_payload, field::match_distance, match.distance_bit_ });
  }
  if (match.length_ < min_length || match.length_ > longest || match.length_ > scratch.size() - produced) {
    return result<void>::fail({ errc::invalid_payload, field::match_length, match.length_bit_ });
  }
  for (std::size_t i = 0; i != match.length_; ++i) {
    scratch.subspan(produced).front() = scratch.subspan(produced - match.distance_).front();
    ++produced;
  }
  return result<void>::success();
}
}// namespace dacoexec::detail::lz77
#endif
