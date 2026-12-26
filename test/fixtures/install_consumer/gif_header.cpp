#include <dacoexec/gif.hpp>
#include <vector>

[[nodiscard]] auto installed_gif_round_trip() -> bool
{
  namespace gif = dacoexec::gif;
  namespace image = dacoexec::image;
  std::array const palette{ image::rgba8{}, image::rgba8{ .red_ = 255 } };
  std::array const indices{ std::byte{ 1 }, std::byte{ 0 } };
  image::view const raster{
    .layout_ = { .width_ = 2, .height_ = 1, .order_ = image::order::indexed }, .pixels_ = indices, .palette_ = palette
  };
  std::vector<std::byte> wire;
  auto sink = [&](std::span<std::byte const> bytes) -> dacoexec::write_result {
    wire.insert(wire.end(), bytes.begin(), bytes.end());
    return { .accepted_ = bytes.size() };
  };
  auto const encoded = gif::encode(raster, sink);
  if (!encoded.has_value() || encoded.value_if()->status_ != dacoexec::encode_status::complete) { return false; }
  auto const info = gif::inspect(wire);
  if (!info.has_value() || info.value_if()->canvas_bytes_ != 8) { return false; }
  gif::decoder decoder;
  std::array<std::byte, 8> canvas{};
  std::array<std::byte, 8> output{};
  if (!decoder.reset({}, canvas).has_value()) { return false; }
  auto const frame = decoder.step(wire, true, output, 128);
  if (!frame.has_value() || *frame.value_if() != gif::status::frame || output != canvas
      || output.front() != std::byte{ 255 }) {
    return false;
  }
  auto const end = decoder.step(std::span(wire).subspan(decoder.progress().consumed_), true, {}, 128);
  return end.has_value() && *end.value_if() == gif::status::done && decoder.progress().verified_bytes_ == output.size();
}
