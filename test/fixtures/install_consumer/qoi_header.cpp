#include <array>
#include <cstddef>
#include <dacoexec/qoi.hpp>
#include <span>
#include <vector>

[[nodiscard]] auto installed_qoi_round_trip() -> bool
{
  namespace qoi = dacoexec::qoi;
  std::array const pixels{ std::byte{ 1 }, std::byte{ 2 }, std::byte{ 3 }, std::byte{ 4 } };
  dacoexec::image::view const source{
    .layout_ = { .width_ = 1, .height_ = 1, .order_ = dacoexec::image::order::rgba }, .pixels_ = pixels, .palette_ = {}
  };
  std::vector<std::byte> file;
  auto sink = [&](std::span<std::byte const> bytes) -> dacoexec::write_result {
    file.insert(file.end(), bytes.begin(), bytes.end());
    return { .accepted_ = bytes.size() };
  };
  auto const encoded = qoi::encode(source, sink);
  if (!encoded.has_value() || encoded.value_if()->status_ != dacoexec::encode_status::complete) { return false; }
  auto const header = qoi::inspect(file);
  if (!header.has_value() || header.value_if()->layout_ != source.layout_) { return false; }
  qoi::decoder decoder;
  if (!decoder.reset({ .max_output_bytes_ = pixels.size() }).has_value()) { return false; }
  std::array<std::byte, 4> output{};
  auto const decoded = decoder.step(file, true, output, 32);
  return decoded.has_value() && *decoded.value_if() == dacoexec::step_status::done
         && decoder.progress().verified_bytes_ == output.size() && output == pixels;
}
