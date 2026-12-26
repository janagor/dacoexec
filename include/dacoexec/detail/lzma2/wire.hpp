//! LZMA2 controls and dictionary properties shared by raw, XZ and archive streams.
#ifndef DACOEXEC_DETAIL_LZMA2_WIRE_HPP
#define DACOEXEC_DETAIL_LZMA2_WIRE_HPP
#include <dacoexec/detail/lzma/model.hpp>

namespace dacoexec::lzma2 {
struct limits
{
  std::uint64_t max_output_bytes_ = detail::lzma::unknown;
  std::uint64_t max_input_bytes_ = detail::lzma::unknown;
  std::uint64_t max_chunks_ = detail::lzma::unknown;
  std::uint32_t dictionary_size_ = lzma::properties{}.dictionary_size_;
};
}// namespace dacoexec::lzma2

namespace dacoexec::detail::lzma2 {
using dacoexec::lzma2::limits;
using lzma::bytes;
using lzma::status;
inline constexpr unsigned copy_reset = 1;
inline constexpr unsigned copy = 2;
inline constexpr unsigned carry = 0x80;
inline constexpr unsigned state = 0xa0;
inline constexpr unsigned properties = 0xc0;
inline constexpr unsigned dictionary = 0xe0;
inline constexpr unsigned high_mask = 0x1f;
inline constexpr unsigned context_bits = 4;
inline constexpr unsigned max_dictionary_property = 40;
inline constexpr unsigned exponent_bias = 11;
inline constexpr unsigned octet = lzma::octet;

constexpr auto supported(lzma::properties props) noexcept -> bool
{ return lzma::valid(props) && props.lc_ + props.lp_ <= context_bits; }

// Validate the property before computing the shift.
constexpr auto dictionary_size(unsigned property) noexcept -> std::uint32_t
{
  if (property > max_dictionary_property) { return 0; }
  if (property == max_dictionary_property) { return std::numeric_limits<std::uint32_t>::max(); }
  return (std::uint32_t{ 2 } | (property & 1U)) << ((property / 2) + exponent_bias);
}

constexpr auto dictionary_property(std::uint32_t size) noexcept -> std::byte
{
  unsigned property = 0;
  while (dictionary_size(property) < size) { ++property; }
  return static_cast<std::byte>(property);
}
}// namespace dacoexec::detail::lzma2
#endif
