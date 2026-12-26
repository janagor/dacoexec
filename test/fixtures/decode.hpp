#ifndef DACOEXEC_FIXTURE_DECODE_HPP
#define DACOEXEC_FIXTURE_DECODE_HPP
#include <algorithm>
#include <cstddef>
#include <dacoexec/decoder.hpp>
#include <span>
#include <vector>

// The same application-side loop builds against the relocated prefix and subproject.
template<class Decoder>
auto decode_fixture(std::span<std::byte const> wire, std::span<std::byte const> expected) -> bool
{
  auto const size = std::max(std::size_t{ 1 }, expected.size());
  std::vector<std::byte> scratch(Decoder::workspace_size(size));
  std::vector<std::byte> output(expected.size());
  Decoder decoder;
  if (!decoder.reset({ size, expected.size() }, scratch).has_value()) { return false; }
  auto const done = decoder.step(wire, true, output, 4 * (wire.size() + size));
  return done.value_if() != nullptr && *done.value_if() == dacoexec::step_status::done
         && decoder.progress().written_ == expected.size() && std::ranges::equal(output, expected);
}

template<class Decoder>
auto decode_lz_fixture(std::span<std::byte const> wire,
  std::span<std::byte const> expected,
  typename Decoder::limits_type options) -> bool
{
  std::vector<std::byte> scratch(Decoder::workspace_size(options)), output(expected.size());
  Decoder decoder;
  if (!decoder.reset(options, scratch).has_value()) { return false; }
  auto const status = decoder.step(wire, true, output, 1024);
  return status.has_value() && *status.value_if() == dacoexec::step_status::done
         && decoder.progress().written_ == expected.size() && std::ranges::equal(output, expected);
}
#endif
