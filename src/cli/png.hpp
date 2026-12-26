#ifndef DACOEXEC_CLI_PNG_HPP
#define DACOEXEC_CLI_PNG_HPP
#include "../decoder_driver.hpp"
#include "../encoder_driver.hpp"
#include "image_io.hpp"
#include <CLI/CLI.hpp>
#include <array>
#include <cstddef>
#include <cstdint>
#include <dacoexec/png.hpp>
#include <filesystem>
#include <limits>
#include <string>
#include <vector>

namespace dacoexec::cli {
class png_command
{
  CLI::App *create_;
  CLI::App *read_;
  std::string input_;
  std::string output_;
  std::string channels_ = "rgb";
  std::uint32_t width_{};
  std::uint32_t height_{};
  static constexpr int byte_depth = image::layout{}.depth_;
  unsigned depth_ = byte_depth;
  unsigned filter_ = 4;
  std::size_t chunk_ = png::encode_options::default_idat_bytes;
  std::uint64_t limit_ = std::numeric_limits<std::uint64_t>::max();
  bool interlace_{};
  bool force_{};

  auto create(image_source &source, temporary_output &output) const -> result<void>
  {
    auto order = image::order::rgb;
    if (channels_ == "rgba") { order = image::order::rgba; }
    if (channels_ == "gray") { order = image::order::gray; }
    if (channels_ == "gray-alpha") { order = image::order::gray_alpha; }
    image::layout const layout{
      .width_ = width_, .height_ = height_, .order_ = order, .depth_ = static_cast<std::uint8_t>(depth_)
    };
    std::vector<std::byte> raster;
    auto const loaded = load_raster(source, layout, std::filesystem::file_size(input_), raster);
    if (!loaded.has_value()) { return loaded; }
    png::encode_options options{};
    options.filter_ = static_cast<png::filter>(filter_);
    options.interlaced_ = interlace_;
    options.idat_bytes_ = chunk_;
    options.limits_.max_output_bytes_ = limit_;
    options.limits_.max_workspace_bytes_ = image::limits::default_pixels;
    return client::require_complete(
      png::encode({ .layout_ = layout, .pixels_ = raster, .palette_ = {} }, output, options));
  }

  auto read(image_source &source, temporary_output &output) const -> result<void>
  {
    std::array<std::byte, png::header_bytes> prefix{};
    auto const loaded = source.prefix(prefix);
    if (loaded.failed_) { return result<void>::fail({ errc::io_error, field::input }); }
    png::limits const limits{ .max_output_bytes_ = limit_, .max_workspace_bytes_ = image::limits::default_pixels };
    auto const info = png::inspect(std::span(prefix).first(loaded.count_), limits);
    if (auto const *error = info.error_if()) { return result<void>::fail(*error); }
    std::vector<std::byte> memory(info.value_if()->workspace_bytes_);
    png::decoder decoder;
    auto const reset = decoder.reset(limits, memory);
    if (!reset.has_value()) { return reset; }
    auto const status = client::drive(decoder, source, output);
    if (auto const *error = status.error_if()) { return result<void>::fail(*error); }
    if (*status.value_if() != step_status::done) { return result<void>::fail({ errc::invalid_state, field::session }); }
    return result<void>::success();
  }

public:
  explicit png_command(CLI::App &app)
    : create_(app.add_subcommand("png-create", "Encode packed unsigned raster rows as static PNG")),
      read_(app.add_subcommand("png-read", "Verify static PNG and write raw rows in source sample order and depth"))
  {
    for (auto *command : { create_, read_ }) {
      command->add_option("input", input_)->required();
      command->add_option("output", output_)->required();
      command->add_option("--max-output-size", limit_);
      command->add_flag("--force", force_);
    }
    create_->add_option("--channels", channels_, "Input order (default rgb)")
      ->check(CLI::IsMember({ "rgb", "rgba", "gray", "gray-alpha" }));
    create_->add_option("--width", width_)->required();
    create_->add_option("--height", height_)->required();
    create_->add_option("--depth", depth_, "Sample bits (default 8), big endian for 16-bit")
      ->check(CLI::IsMember({ 1, 2, 4, byte_depth, 2 * byte_depth }));
    create_->add_option("--filter", filter_, "PNG filter number (0-4, default Paeth)")->check(CLI::Range(0U, 4U));
    create_->add_option("--chunk-size", chunk_, "Maximum IDAT bytes");
    create_->add_flag("--interlace", interlace_, "Write Adam7 passes");
  }

  [[nodiscard]] auto parsed() const -> bool { return create_->parsed() || read_->parsed(); }

  auto run() const -> result<void>
  {
    return process_image(
      input_, output_, force_, [this](image_source &source, temporary_output &output) -> result<void> {
        return create_->parsed() ? create(source, output) : read(source, output);
      });
  }
};
}// namespace dacoexec::cli
#endif
