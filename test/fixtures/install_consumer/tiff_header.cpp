#include <array>
#include <cstddef>
#include <dacoexec/archive.hpp>
#include <dacoexec/decoder.hpp>
#include <dacoexec/encoder.hpp>
#include <dacoexec/image.hpp>
#include <dacoexec/tiff.hpp>
#include <span>
#include <vector>

[[nodiscard]] auto installed_tiff_round_trip() -> bool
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
  auto const encoded = dacoexec::tiff::encode(image, sink);
  if (!encoded.has_value() || encoded.value_if()->status_ != dacoexec::encode_status::complete) { return false; }

  dacoexec::archive::memory_source const source{ file };
  dacoexec::tiff::index index;
  if (!index.reset(file.size()).has_value()) { return false; }
  auto const found = index.step(source, 512);
  if (!found.has_value() || *found.value_if() != dacoexec::tiff::index_status::page
      || index.current().info().layout_ != image.layout_) {
    return false;
  }
  std::vector<std::byte> scratch(index.current().workspace_size());
  std::array<std::byte, 4> output{};
  dacoexec::tiff::decoder decoder;
  if (!decoder.reset(index.current(), {}, scratch).has_value()) { return false; }
  auto const decoded = decoder.step(source, output, 512);
  return decoded.has_value() && *decoded.value_if() == dacoexec::step_status::done
         && decoder.progress().delivered_bytes_ == output.size() && pixels == output;
}
