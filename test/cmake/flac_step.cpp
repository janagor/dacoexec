#include <cstddef>
#include <dacoexec/flac_decoder.hpp>
#include <span>

auto step(dacoexec::flac::decoder &reader,
  std::span<std::byte const> input,
  std::span<std::byte> output,
  bool final,
  unsigned work)
{ return reader.step(input, final, output, work); }
