#ifndef DACOEXEC_CLI_TIFF_HPP
#define DACOEXEC_CLI_TIFF_HPP
#include "../encoder_driver.hpp"
#include "archive_io.hpp"
#include "image_io.hpp"
#include "temporary_output.hpp"
#include <CLI/CLI.hpp>
#include <array>
#include <cstddef>
#include <cstdint>
#include <dacoexec/tiff.hpp>
#include <filesystem>
#include <iostream>
#include <limits>
#include <optional>
#include <span>
#include <string>
#include <vector>

namespace dacoexec::cli {
class tiff_command
{
  CLI::App *create_;
  CLI::App *read_;
  CLI::App *list_;
  std::string input_;
  std::string output_;
  std::string channels_ = "rgb";
  std::string method_ = "raw";
  std::uint32_t width_{};
  std::uint32_t height_{};
  static constexpr int byte_depth = image::layout{}.depth_;
  unsigned depth_ = byte_depth;
  unsigned page_{};
  std::uint64_t limit_ = std::numeric_limits<std::uint64_t>::max();
  tiff::encode_options options_;
  bool big_{};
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
    auto options = options_;
    if (big_) { options.order_ = tiff::byte_order::big; }
    if (method_ == "packbits") { options.compression_ = tiff::compression::packbits; }
    if (method_ == "lzw") { options.compression_ = tiff::compression::lzw; }
    if (method_ == "deflate") { options.compression_ = tiff::compression::deflate; }
    options.limits_.max_output_bytes_ = limit_;
    return client::require_complete(
      tiff::encode({ .layout_ = layout, .pixels_ = raster, .palette_ = {} }, output, options));
  }

  auto read(file_source &source, tiff::page const &item) const -> result<void>
  {
    if (std::filesystem::exists(output_) && (!force_ || std::filesystem::equivalent(input_, output_))) {
      return result<void>::fail({ errc::invalid_argument, field::output });
    }
    if (item.pixel_bytes() > limit_) { return result<void>::fail({ errc::output_limit_exceeded, field::output }); }
    std::vector<std::byte> memory(item.workspace_size());
    tiff::decoder reader;
    auto const reset = reader.reset(item, { .max_output_bytes_ = limit_ }, memory);
    if (!reset.has_value()) { return reset; }
    temporary_output output(output_);
    constexpr std::size_t page_size = 16384;
    std::array<std::byte, page_size> page{};
    for (;;) {
      auto const status = reader.step(source, page, 4096);
      if (auto const *error = status.error_if()) { return result<void>::fail(*error); }
      auto const sent = output.write(std::span(page).first(reader.progress().written_));
      if (!sent.has_value()) { return sent; }
      if (*status.value_if() == step_status::done) { return output.publish(output_, force_); }
    }
  }

public:
  explicit tiff_command(CLI::App &app)
    : create_(app.add_subcommand("tiff-create", "Encode packed unsigned raster rows as one TIFF page")),
      read_(app.add_subcommand("tiff-read", "Decode one TIFF page to packed interleaved rows")),
      list_(
        app.add_subcommand("tiff-list", "List page index, width, height, channels, sample bits and compression tag"))
  {
    list_->add_option("input", input_)->required();
    read_->add_option("--page", page_, "Zero-based page index (default 0)");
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
    create_->add_option("--compression", method_, "TIFF compression (default raw)")
      ->check(CLI::IsMember({ "raw", "packbits", "lzw", "deflate" }));
    create_->add_option("--rows", options_.rows_, "Rows per strip or tile");
    create_->add_option("--tile-width", options_.tile_width_, "Use tiles with dimensions divisible by 16");
    create_->add_flag("--bigtiff", options_.bigtiff_, "Write 64-bit offsets");
    create_->add_flag("--big-endian", big_, "Use big-endian fields and samples");
    create_->add_flag("--planar", options_.planar_, "Separate channel planes");
    create_->add_flag("--predictor", options_.predictor_, "Horizontal differencing for LZW or Deflate");
    create_->add_flag("--white-zero", options_.white_zero_, "Store inverted grayscale samples");
  }

  [[nodiscard]] auto parsed() const -> bool { return list_->parsed() || create_->parsed() || read_->parsed(); }

  auto run() const -> result<void>
  {
    if (create_->parsed()) {
      return process_image(
        input_, output_, force_, [this](image_source &source, temporary_output &output) -> result<void> {
          return create(source, output);
        });
    }
    file_source source(input_);
    if (!source.open()) { return result<void>::fail({ errc::io_error, field::input }); }
    tiff::index index;
    auto const reset = index.reset(std::filesystem::file_size(input_));
    if (!reset.has_value()) { return reset; }
    std::optional<tiff::page> selected;
    for (;;) {
      auto const next = index.step(source, 4096);
      if (auto const *bad = next.error_if()) { return result<void>::fail(*bad); }
      if (*next.value_if() == tiff::index_status::done) { break; }
      if (*next.value_if() != tiff::index_status::page) { continue; }
      auto const &item = index.current();
      if (list_->parsed()) {
        auto const &layout = item.info().layout_;
        std::cout << item.index() << '\t' << layout.width_ << '\t' << layout.height_ << '\t'
                  << image::channels(layout.order_) << '\t' << static_cast<unsigned>(layout.depth_) << '\t'
                  << static_cast<unsigned>(item.info().compression_) << '\n';
      } else if (item.index() == page_) {
        selected = item;
      }
    }
    if (list_->parsed()) {
      std::cout.flush();
      if (!std::cout) { return result<void>::fail({ errc::io_error, field::output }); }
      return result<void>::success();
    }
    if (!selected) { return result<void>::fail({ errc::invalid_argument, field::frame_count }); }
    return read(source, *selected);
  }
};
}// namespace dacoexec::cli
#endif
