//! \file
//! Bit packing for unsigned 64-bit words. Counts are supplied out of band.
#ifndef DACOEXEC_PACKING_HPP
#define DACOEXEC_PACKING_HPP
#include <cstddef>
#include <cstdint>
#include <dacoexec/detail/packing/fixed.hpp>
#include <dacoexec/detail/packing/frame.hpp>
#include <dacoexec/detail/packing/simple8b.hpp>
#include <dacoexec/error.hpp>
#include <dacoexec/result.hpp>
#include <span>
#include <vector>

namespace dacoexec::packing {
inline constexpr std::size_t default_input_bytes = 32U << 20U;
inline constexpr std::size_t default_word_count = 2U << 20U;

struct decode_options
{
  std::size_t max_input_bytes_ = default_input_bytes;
  std::size_t max_words_ = default_word_count;
};

}// namespace dacoexec::packing

namespace dacoexec::detail::packing {
inline auto check_count(std::size_t count) -> void
{
  if (count > std::vector<std::uint64_t>{}.max_size()) { throw exception(errc::numeric_overflow); }
}

}// namespace dacoexec::detail::packing

namespace dacoexec::packing {

//! Pack low bits first, with zero padding to a whole byte. Width must be 0 through 64.
[[nodiscard]] inline auto pack(std::span<std::uint64_t const> input, std::size_t width) -> std::vector<std::byte>
{
  if (width > detail::packing::word_bits) { throw exception(errc::invalid_argument); }
  detail::packing::check_count(input.size());
  std::vector<std::byte> output;
  output.reserve(detail::packing::packed_size(input.size(), width));
  detail::packing::append_fields(output, width, input);
  return output;
}

//! Unpack exactly count words, including count zeros for an empty width-zero block.
[[nodiscard]] inline auto unpack(std::span<std::byte const> input,
  std::size_t width,
  std::size_t count,
  std::span<std::uint64_t> output,
  decode_options options = {}) noexcept -> result<void>
{
  if (width > detail::packing::word_bits) { return result<void>::fail({ errc::invalid_argument, field::limits }); }
  auto const checked =
    detail::packing::check_input(input, count, output.size(), options.max_input_bytes_, options.max_words_);
  if (!checked.has_value()) { return checked; }
  return detail::packing::read_block(input, output.first(count), width);
}

//! Write consecutive blocks of up to 128 words, each relative to its minimum.
[[nodiscard]] inline auto encode_for(std::span<std::uint64_t const> input) -> std::vector<std::byte>
{
  detail::packing::check_count(input.size());
  return detail::packing::encode_frames(input);
}

//! Recover count words from minimal-width frames of reference.
[[nodiscard]] inline auto decode_for(std::span<std::byte const> input,
  std::size_t count,
  std::span<std::uint64_t> output,
  decode_options options = {}) noexcept -> result<void>
{
  auto const checked =
    detail::packing::check_input(input, count, output.size(), options.max_input_bytes_, options.max_words_);
  if (!checked.has_value()) { return checked; }
  return detail::packing::read_frames(input, output.first(count));
}

//! Greedily group values below 2^60 and write little-endian Simple-8b words.
[[nodiscard]] inline auto encode_simple8b(std::span<std::uint64_t const> input) -> std::vector<std::byte>
{
  detail::packing::check_count(input.size());
  return detail::packing::encode_simple8b(input);
}

//! Expand whole selector groups to exactly count words, including implicit runs of ones.
[[nodiscard]] inline auto decode_simple8b(std::span<std::byte const> input,
  std::size_t count,
  std::span<std::uint64_t> output,
  decode_options options = {}) noexcept -> result<void>
{
  auto const checked =
    detail::packing::check_input(input, count, output.size(), options.max_input_bytes_, options.max_words_);
  if (!checked.has_value()) { return checked; }
  return detail::packing::read_groups(input, output.first(count));
}

}// namespace dacoexec::packing
#endif
