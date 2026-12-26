#include "../test/support/png_schedules.hpp"
#include <cstddef>
#include <cstdlib>
#include <dacoexec/png.hpp>
#include <span>
#include <vector>

extern "C" auto LLVMFuzzerTestOneInput(unsigned char const *data, std::size_t size) -> int
{
  using namespace dacoexec;
  if (size < 3 || size > 4096) { return 0; }
  auto const input = std::as_bytes(std::span(data, size));
  auto const width = 1U + std::to_integer<unsigned>(input.front()) % static_cast<unsigned>(size / 3);
  auto const height = static_cast<std::uint32_t>(size / (3 * width));
  auto const pixels = input.first(3 * width * height);
  image::view const raster{ .layout_ = { .width_ = width, .height_ = height }, .pixels_ = pixels, .palette_ = {} };
  std::vector<std::byte> wire;
  auto sink = [&](std::span<std::byte const> bytes) {
    wire.insert(wire.end(), bytes.begin(), bytes.end());
    return write_result{ .accepted_ = bytes.size() };
  };
  png::encode_options options{};
  options.interlaced_ = size % 2 != 0;
  options.filter_ = static_cast<png::filter>(size % 5);
  options.idat_bytes_ = 1 + size % 256;
  auto const encoded = png::encode(raster, sink, options);
  if (!encoded.has_value() || encoded.value_if()->output_bytes_ != wire.size()) { std::abort(); }
  auto const seen = test::observe_png(wire, { .quota_ = 8, .page_ = 42, .split_ = wire.size() / 2 });
  if (seen.error_ || seen.verified_ != pixels.size() || seen.hash_ != detail::support::crc32(pixels)) { std::abort(); }
  return 0;
}
