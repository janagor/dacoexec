#include <array>
#include <cstddef>
#include <dacoexec/png.hpp>
#include <span>
#include <vector>

[[nodiscard]] auto installed_png_round_trip() -> bool
{
  std::array const pixels{ std::byte{ 0x20 }, std::byte{ 0x40 }, std::byte{ 0x60 }, std::byte{ 0x80 } };
  dacoexec::image::view const image{
    .layout_ = { .width_ = 1, .height_ = 1, .order_ = dacoexec::image::order::rgba }, .pixels_ = pixels, .palette_ = {}
  };
  std::vector<std::byte> file;
  auto sink = [&](std::span<std::byte const> bytes) -> dacoexec::write_result {
    file.insert(file.end(), bytes.begin(), bytes.end());
    return { .accepted_ = bytes.size() };
  };
  auto const encoded = dacoexec::png::encode(image, sink);
  if (!encoded.has_value() || encoded.value_if()->status_ != dacoexec::encode_status::complete) { return false; }

  auto const header = dacoexec::png::inspect(file);
  if (!header.has_value() || header.value_if()->layout_ != image.layout_) { return false; }
  std::vector<std::byte> scratch(header.value_if()->workspace_bytes_);
  std::array<std::byte, 4> output{};
  dacoexec::png::decoder decoder;
  if (!decoder.reset({}, scratch).has_value()) { return false; }
  auto const decoded = decoder.step(file, true, output, 512);
  return decoded.has_value() && *decoded.value_if() == dacoexec::step_status::done
         && decoder.progress().verified_bytes_ == output.size() && pixels == output;
}
