#include "../test/support/qoi_schedules.hpp"
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <dacoexec/qoi.hpp>
#include <span>
#include <vector>

extern "C" auto LLVMFuzzerTestOneInput(unsigned char const *data, std::size_t size) -> int
{
  using namespace dacoexec;
  if (size < 4 || size > 4096) { return 0; }
  auto const input = std::as_bytes(std::span(data, size));
  auto const channels = size % 2 == 0 ? 4U : 3U;
  auto const width = 1U + std::to_integer<unsigned>(input.front()) % static_cast<unsigned>(size / channels);
  auto const height = static_cast<std::uint32_t>(size / (channels * width));
  auto const pixels = input.first(channels * width * height);
  image::view const raster{
    .layout_ = { .width_ = width, .height_ = height, .order_ = channels == 4 ? image::order::rgba : image::order::rgb },
    .pixels_ = pixels,
    .palette_ = {}
  };
  std::vector<std::byte> wire;
  auto sink = [&](std::span<std::byte const> bytes) -> write_result {
    wire.insert(wire.end(), bytes.begin(), bytes.end());
    return { .accepted_ = bytes.size() };
  };
  auto const encoded = qoi::encode(raster, sink);
  if (!encoded.has_value() || encoded.value_if()->output_bytes_ != wire.size()) { std::abort(); }
  auto const seen = test::observe_qoi(wire, { .quota_ = 8, .page_ = 42, .split_ = wire.size() / 2 });
  if (seen.error_ || seen.verified_ != pixels.size() || seen.hash_ != detail::support::crc32(pixels)) { std::abort(); }
  return 0;
}
