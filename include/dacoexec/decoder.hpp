//! Shared incremental decoder protocol.
#ifndef DACOEXEC_DECODER_HPP
#define DACOEXEC_DECODER_HPP

#include <cstddef>
#include <cstdint>
#include <dacoexec/result.hpp>// IWYU pragma: export

namespace dacoexec {
enum class step_status : std::uint8_t { need_input, need_output, yielded, done, cancelled };
using work_quota = std::uint32_t;

struct decode_progress
{
  std::size_t consumed_ = 0;//!< Bytes taken from this call's input.
  std::size_t written_ = 0;//!< Bytes placed into this call's output.
  std::uint64_t input_bytes_ = 0;
  std::uint64_t bit_offset_ = 0;//!< Logical cursor, excluding prefetched bits.
  std::uint64_t reserved_bytes_ = 0;
  std::uint64_t decoded_bytes_ = 0;
  std::uint64_t delivered_bytes_ = 0;
  std::uint64_t verified_bytes_ = 0;//!< Contiguous prefix passing integrity checks.
  std::uint64_t frames_ = 0;
  std::uint64_t blocks_ = 0;
  std::uint64_t members_ = 0;
  bool complete_ = false;//!< Structural completion and EOF.
  constexpr auto operator==(decode_progress const &) const noexcept -> bool = default;
};
}// namespace dacoexec
#endif
