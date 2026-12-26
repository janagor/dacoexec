#ifndef DACOEXEC_CLI_QOI_HPP
#define DACOEXEC_CLI_QOI_HPP
#include "../encoder_driver.hpp"
#include "image_io.hpp"
#include <CLI/CLI.hpp>
#include <cstddef>
#include <cstdint>
#include <dacoexec/qoi.hpp>
#include <filesystem>
#include <limits>
#include <string>
#include <vector>

namespace dacoexec::cli {
class qoi_command
{
  CLI::App *create_;
  CLI::App *read_;
  std::string input_;
  std::string output_;
  std::string channels_;
  std::string space_ = "srgb";
  std::uint32_t width_{};
  std::uint32_t height_{};
  std::uint64_t limit_ = std::numeric_limits<std::uint64_t>::max();
  bool force_{};

  auto create(image_source &source, temporary_output &output) const -> result<void>
  {
    auto const order = channels_ == "rgba" ? image::order::rgba : image::order::rgb;
    image::layout const layout{ .width_ = width_, .height_ = height_, .order_ = order };
    std::vector<std::byte> raster;
    auto const loaded = load_raster(source, layout, std::filesystem::file_size(input_), raster);
    if (!loaded.has_value()) { return loaded; }
    qoi::encode_options options{};
    options.colorspace_ = space_ == "linear" ? qoi::colorspace::linear : qoi::colorspace::srgb;
    options.limits_.max_output_bytes_ = limit_;
    return client::require_complete(
      qoi::encode({ .layout_ = layout, .pixels_ = raster, .palette_ = {} }, output, options));
  }

  auto read(image_source &source, temporary_output &output) const -> result<void>
  {
    auto requested = qoi::output::source;
    if (channels_ == "rgb") { requested = qoi::output::rgb; }
    if (channels_ == "rgba") { requested = qoi::output::rgba; }
    qoi::decoder decoder;
    auto const reset = decoder.reset({ .max_output_bytes_ = limit_ }, requested);
    if (!reset.has_value()) { return reset; }
    return decode_image(decoder, source, output);
  }

public:
  explicit qoi_command(CLI::App &app)
    : create_(app.add_subcommand("qoi-create", "Encode packed RGB8 or RGBA8 rows as QOI")),
      read_(app.add_subcommand("qoi-read", "Verify QOI and write packed RGB8 or RGBA8 rows"))
  {
    for (auto *command : { create_, read_ }) {
      command->add_option("input", input_)->required();
      command->add_option("output", output_)->required();
      command->add_option("--max-output-size", limit_);
      command->add_flag("--force", force_);
    }
    create_->add_option("--channels", channels_, "Input order (default rgb)")->check(CLI::IsMember({ "rgb", "rgba" }));
    create_->add_option("--width", width_)->required();
    create_->add_option("--height", height_)->required();
    create_->add_option("--colorspace", space_, "Metadata only (default srgb)")
      ->check(CLI::IsMember({ "srgb", "linear" }));
    read_->add_option("--channels", channels_, "Output order (default from header)")
      ->check(CLI::IsMember({ "rgb", "rgba" }));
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
