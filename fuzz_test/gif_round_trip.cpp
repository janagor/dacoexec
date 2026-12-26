#include "../test/support/gif_schedules.hpp"
#include <cstdlib>
#include <dacoexec/gif.hpp>
#include <vector>

extern "C" auto LLVMFuzzerTestOneInput(unsigned char const *data, std::size_t size) -> int
{
  using namespace dacoexec;
  if (size == 0 || size > 4096) { return 0; }
  auto const input = std::span(data, size);
  auto const width = static_cast<std::uint32_t>(std::min<std::size_t>(size, 1U + input.front()));
  auto const height = static_cast<std::uint32_t>(size / width);
  auto const count = 2U << (input.back() & 7U);
  std::array<image::rgba8, 256> entries{};
  for (std::size_t i = 0; i < entries.size(); ++i) { entries.at(i).red_ = static_cast<std::uint8_t>(i); }
  std::vector<std::byte> indices;
  std::vector<std::byte> expected;
  for (auto index : input.first(width * height)) {
    auto const value = static_cast<std::byte>(index % count);
    indices.push_back(value);
    expected.insert(expected.end(), { value, std::byte{}, std::byte{}, std::byte{ 255 } });
  }
  std::vector<std::byte> wire;
  auto sink = [&](std::span<std::byte const> bytes) -> write_result {
    wire.insert(wire.end(), bytes.begin(), bytes.end());
    return { .accepted_ = bytes.size() };
  };
  auto const palette = std::span(entries).first(count);
  bool const local = (input.front() & 2U) != 0;
  gif::screen screen{ .width_ = static_cast<std::uint16_t>(width),
    .height_ = static_cast<std::uint16_t>(height),
    .palette_ = {},
    .repeats_ = {} };
  gif::frame frame{ .raster_ = { .layout_ = { .width_ = width, .height_ = height, .order_ = image::order::indexed },
                      .pixels_ = indices,
                      .palette_ = {} },
    .interlaced_ = (input.front() & 1U) != 0 };
  if (local) {
    frame.raster_.palette_ = palette;
  } else {
    screen.palette_ = palette;
  }
  auto const encoded =
    gif::encode(screen, std::span(&frame, 1), sink, { .sub_block_bytes_ = 1U + (input.back() % 255U) });
  if (!encoded.has_value() || encoded.value_if()->output_bytes_ != wire.size()) { std::abort(); }
  auto const seen = test::observe_gif(wire, { .quota_ = 8, .page_ = 42, .split_ = wire.size() / 2 });
  if (seen.error_ || seen.verified_ != expected.size() || seen.hash_ != detail::support::crc32(expected)) {
    std::abort();
  }
  return 0;
}
