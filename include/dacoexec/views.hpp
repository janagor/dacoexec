//! \file
//! Archive, byte/bit, and integer range adaptors. Concrete view and iterator types are unspecified.
#ifndef DACOEXEC_VIEWS_HPP
#define DACOEXEC_VIEWS_HPP
#include <cstddef>
#include <cstdint>
#include <dacoexec/detail/mtf/list.hpp>
#include <dacoexec/detail/views/bits.hpp>
#include <dacoexec/detail/views/bytes.hpp>
#include <dacoexec/detail/views/mtf.hpp>
#include <dacoexec/detail/views/transform.hpp>
#include <dacoexec/detail/views/zigzag.hpp>
#include <limits>

namespace dacoexec::views {
//! Normalize compatible byte elements to std::byte on dereference.
[[nodiscard]] constexpr auto bytes() { return ::dacoexec::detail::views::bytes_closure{}; }

//! Stage one vector of at most block_size bytes at a time. Zero is invalid.
[[nodiscard]] constexpr auto blocks(std::size_t block_size)
{ return ::dacoexec::detail::views::byte_blocks_closure{ ::dacoexec::detail::views::blocks(block_size) }; }

//! Lazily yields MSB-first bool bits from byte input.
[[nodiscard]] constexpr auto bits() { return ::dacoexec::detail::views::bits(); }

namespace encode {
  //! Map bytes to ranks with one move-to-front list per pass.
  [[nodiscard]] constexpr auto mtf()
  { return ::dacoexec::detail::views::mtf_closure<&::dacoexec::detail::mtf::list::encode>{}; }

  //! Maps signed integers to uint64_t, keeping values near zero small.
  //! Mapping views use transform semantics: values are computed on dereference
  //! without caching. Signed input types up to 64 bits are accepted.
  [[nodiscard]] constexpr auto zigzag() { return ::dacoexec::detail::views::encode::zigzag(); }

}// namespace encode

namespace decode {
  //! Restore symbols with one move-to-front list per pass.
  [[nodiscard]] constexpr auto mtf()
  { return ::dacoexec::detail::views::mtf_closure<&::dacoexec::detail::mtf::list::decode>{}; }

  //! Reverses ZigZag mapping of unsigned integers, yielding int64_t.
  [[nodiscard]] constexpr auto zigzag() { return ::dacoexec::detail::views::decode::zigzag(); }

}// namespace decode

}// namespace dacoexec::views

#endif// DACOEXEC_VIEWS_HPP
