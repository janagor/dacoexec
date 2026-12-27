#include <cstddef>
#include <dacoexec/decoder.hpp>
#include <dacoexec/lz78/decoder.hpp>
#include <dacoexec/lzw/decoder.hpp>
#include <dacoexec/result.hpp>
#include <span>

auto advance_lz78(dacoexec::lz78::decoder &decoder,
  std::span<std::byte const> input,
  std::span<std::byte> output,
  bool final,
  dacoexec::work_quota work) noexcept -> dacoexec::result<dacoexec::step_status>
{ return decoder.step(input, final, output, work); }

auto advance_lzw(dacoexec::lzw::decoder &decoder,
  std::span<std::byte const> input,
  std::span<std::byte> output,
  bool final,
  dacoexec::work_quota work) noexcept -> dacoexec::result<dacoexec::step_status>
{ return decoder.step(input, final, output, work); }
