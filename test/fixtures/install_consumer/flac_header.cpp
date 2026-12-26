#include <algorithm>
#include <array>
#include <cstddef>
#include <dacoexec/decoder.hpp>
#include <dacoexec/encoder.hpp>
#include <dacoexec/flac.hpp>
#include <span>
#include <vector>

[[nodiscard]] auto installed_flac_round_trip() -> bool
{
  namespace flac = dacoexec::flac;
  constexpr std::size_t count = 512;
  std::array<std::byte, count> plain{};
  for (std::size_t i = 0; i < plain.size(); ++i) { plain.at(i) = static_cast<std::byte>(i % 4); }
  auto pending = std::span<std::byte const>(plain);
  auto read = [&](std::span<std::byte> page) -> dacoexec::read_result {
    auto const size = std::min(page.size(), pending.size());
    std::ranges::copy(pending.first(size), page.begin());
    pending = pending.subspan(size);
    return { .count_ = size, .final_ = pending.empty() };
  };
  std::vector<std::byte> wire;
  auto write = [&](std::span<std::byte const> bytes) -> dacoexec::write_result {
    wire.insert(wire.end(), bytes.begin(), bytes.end());
    return { .accepted_ = bytes.size() };
  };
  auto const encoded = flac::encode(read, write, { .block_size_ = 256 });
  if (!encoded.has_value() || encoded.value_if()->status_ != dacoexec::encode_status::complete) { return false; }
  flac::decoder stream;
  flac::limits const limits{ .max_output_bytes_ = plain.size(), .max_block_size_ = 256, .max_channels_ = 2 };
  std::vector<std::byte> scratch(stream.workspace_size(limits));
  if (!stream.reset(limits, scratch).has_value()) { return false; }
  std::array<std::byte, count> output{};
  auto const step = stream.step(wire, true, output, 4096);
  return step.has_value() && *step.value_if() == dacoexec::step_status::done && plain == output
         && stream.progress().delivered_bytes_ == output.size() && stream.progress().frames_ == 1;
}
