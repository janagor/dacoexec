//! Greedy token groups in a bounded candidate buffer.
#ifndef DACOEXEC_LZ77_GROUPED_PACK_HPP
#define DACOEXEC_LZ77_GROUPED_PACK_HPP
#include <cstddef>
#include <dacoexec/detail/lz77/matcher.hpp>
#include <dacoexec/detail/support/byte.hpp>
#include <span>

namespace dacoexec::detail::lz77 {
template<class Profile>
auto grouped_pack(std::span<std::byte const> input, std::span<std::byte> destination) -> std::size_t
{
  std::size_t written = 0;
  std::size_t flags = 0;
  unsigned bit = 0;
  bool exhausted = false;
  bounded_matcher<Profile::window, Profile::longest>(input, {}).parse([&](token const &next) -> void {
    if (exhausted) { return; }
    bool const literal = next.distance_ == 0;
    auto const width = literal ? 1U : Profile::width;
    if (destination.size() - written < width + static_cast<std::size_t>(bit == 0)) {
      exhausted = true;
      return;
    }
    if (bit == 0) {
      flags = written++;
      destination.subspan(flags).front() = std::byte{};
    }
    if (literal == Profile::literal_flag) { destination.subspan(flags).front() |= std::byte{ 1 } << bit; }
    if (literal) {
      destination.subspan(written++).front() = next.literal_;
    } else {
      for (auto value : Profile::match(next)) { destination.subspan(written++).front() = value; }
    }
    bit = (bit + 1U) % support::bits_per_byte;
  });
  return exhausted ? 0 : written;
}
}// namespace dacoexec::detail::lz77
#endif
