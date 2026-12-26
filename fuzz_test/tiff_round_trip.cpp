#include "../test/support/tiff_schedules.hpp"
#include <array>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <dacoexec/detail/support/crc32.hpp>
#include <dacoexec/encoder.hpp>
#include <dacoexec/image.hpp>
#include <dacoexec/tiff.hpp>
#include <span>
#include <vector>

// NOLINTBEGIN(cppcoreguidelines-avoid-magic-numbers,readability-magic-numbers) Schedule selectors.
// NOLINTNEXTLINE(readability-identifier-naming) libFuzzer entry point.
extern "C" auto LLVMFuzzerTestOneInput(unsigned char const *data, std::size_t size) -> int
{
  namespace tiff = dacoexec::tiff;
  if (size < 3 || size > 4096) { return 0; }
  auto const input = std::as_bytes(std::span(data, size));
  auto const mode = std::to_integer<unsigned>(input.front());
  auto const width = 1U + static_cast<unsigned>(size / 96);
  auto const stride = std::size_t{ 3 } * width;
  auto const height = static_cast<std::uint32_t>(size / stride);
  auto const pixels = input.first(stride * height);
  dacoexec::image::view const raster{
    .layout_ = { .width_ = width, .height_ = height }, .pixels_ = pixels, .palette_ = {}
  };
  std::vector<std::byte> wire;
  auto const sink = [&](std::span<std::byte const> part) -> dacoexec::write_result {
    wire.insert(wire.end(), part.begin(), part.end());
    return { .accepted_ = part.size() };
  };
  constexpr std::array methods{
    tiff::compression::raw, tiff::compression::packbits, tiff::compression::lzw, tiff::compression::deflate
  };
  tiff::encode_options options{};
  options.compression_ = methods.at(mode % 4);
  options.bigtiff_ = (mode & 4U) != 0;
  options.order_ = (mode & 8U) != 0 ? tiff::byte_order::big : tiff::byte_order::little;
  options.rows_ = 16;
  options.tile_width_ = (mode & 16U) != 0 ? 16U : 0U;
  options.planar_ = (mode & 32U) != 0;
  options.predictor_ = mode % 4 >= 2 && (mode & 64U) != 0;
  auto const encoded = tiff::encode(raster, sink, options);
  if (!encoded.has_value() || encoded.value_if()->output_bytes_ != wire.size()) { std::abort(); }
  auto const seen = dacoexec::test::observe_tiff(wire, { .split_ = wire.size() / 2, .quota_ = 8 });
  if (seen.error_ || seen.bytes_ != pixels.size() || seen.hash_ != dacoexec::detail::support::crc32(pixels)) {
    std::abort();
  }
  return 0;
}

// NOLINTEND(cppcoreguidelines-avoid-magic-numbers,readability-magic-numbers)
