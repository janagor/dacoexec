//! \file
//! Bit packing for unsigned 64-bit words. Counts are supplied out of band.
#ifndef DACOEXEC_PACKING_HPP
#define DACOEXEC_PACKING_HPP
#include <cstddef>
#include <cstdint>
#include <dacoexec/detail/packing/fixed.hpp>
#include <dacoexec/detail/packing/frame.hpp>
#include <dacoexec/error.hpp>
#include <span>
#include <vector>

namespace dacoexec::packing {
struct decode_options
{
  std::size_t max_input_bytes_ = 32U << 20U;
  std::size_t max_words_ = 2U << 20U;
};

}// namespace dacoexec::packing

namespace dacoexec::detail::packing {
inline auto check_count(std::size_t count) -> void
{
  if (count > std::vector<std::uint64_t>{}.max_size()) { throw exception(errc::numeric_overflow); }
}

inline auto check_decode(std::span<std::byte const> input, std::size_t count, dacoexec::packing::decode_options options)
  -> void
{
  if (input.size() > options.max_input_bytes_) { throw exception(errc::capacity_exceeded); }
  if (count > options.max_words_) { throw exception(errc::output_limit_exceeded); }
  check_count(count);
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
  detail::packing::append_fields(output, input, width);
  return output;
}

//! Unpack exactly count words, including count zeros for an empty width-zero block.
[[nodiscard]] inline auto
  unpack(std::span<std::byte const> input, std::size_t width, std::size_t count, decode_options options = {})
    -> std::vector<std::uint64_t>
{
  if (width > detail::packing::word_bits) { throw exception(errc::invalid_argument); }
  detail::packing::check_decode(input, count, options);
  detail::packing::require_extent(input, detail::packing::packed_size(count, width));
  std::vector<std::uint64_t> output(count);
  detail::packing::read_fields(input, output, width);
  return output;
}

//! Write consecutive blocks of up to 128 words, each relative to its minimum.
[[nodiscard]] inline auto encode_for(std::span<std::uint64_t const> input) -> std::vector<std::byte>
{
  detail::packing::check_count(input.size());
  return detail::packing::encode_frames(input);
}

//! Recover count words from minimal-width frames of reference.
[[nodiscard]] inline auto decode_for(std::span<std::byte const> input, std::size_t count, decode_options options = {})
  -> std::vector<std::uint64_t>
{
  detail::packing::check_decode(input, count, options);
  return detail::packing::decode_frames(input, count);
}
}// namespace dacoexec::packing
#endif
