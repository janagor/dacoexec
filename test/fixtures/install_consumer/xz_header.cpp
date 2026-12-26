#include <algorithm>
#include <array>
#include <cstddef>
#include <dacoexec/decoder.hpp>
#include <dacoexec/encoder.hpp>
#include <dacoexec/xz.hpp>
#include <span>
#include <vector>

[[nodiscard]] auto installed_xz_round_trip() -> bool
{
  namespace xz = dacoexec::xz;
  constexpr std::size_t count = 64;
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
  auto const encoded =
    xz::encode(read, write, { .block_size_ = 32, .chunk_size_ = 17, .properties_ = { .dictionary_size_ = 4096 } });
  if (!encoded.has_value() || encoded.value_if()->status_ != dacoexec::encode_status::complete) { return false; }
  xz::decoder stream;
  xz::limits const limits{ .max_output_bytes_ = plain.size(), .max_records_ = 2, .max_dictionary_bytes_ = 4096 };
  std::vector<std::byte> scratch(stream.workspace_size(limits));
  if (!stream.reset(limits, scratch).has_value()) { return false; }
  std::array<std::byte, count> output{};
  auto const step = stream.step(wire, true, output, 256);
  return step.has_value() && *step.value_if() == dacoexec::step_status::done && plain == output
         && stream.progress().delivered_bytes_ == output.size() && stream.progress().frames_ == 1;
}
