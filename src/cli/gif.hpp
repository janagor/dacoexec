#ifndef DACOEXEC_CLI_GIF_HPP
#define DACOEXEC_CLI_GIF_HPP
#include "../encoder_driver.hpp"
#include "image_io.hpp"
#include <CLI/CLI.hpp>
#include <dacoexec/gif.hpp>
#include <iostream>
#include <string>
#include <vector>

namespace dacoexec::cli {
// Adapt GIF's extra frame event to the native byte driver.
struct gif_reader
{
  gif::decoder decoder_;
  bool timing_{};

  auto cancel() noexcept -> result<gif::status> { return decoder_.cancel(); }

  [[nodiscard]] auto progress() const noexcept -> decode_progress { return decoder_.progress(); }

  auto step(std::span<std::byte const> input, bool final, std::span<std::byte> output, work_quota quota)
    -> result<step_status>
  {
    using outcome = result<step_status>;
    auto const next = decoder_.step(input, final, output, quota);
    if (auto const *error = next.error_if()) { return outcome::fail(*error); }
    switch (*next.value_if()) {
    case gif::status::done:
      return outcome::success(step_status::done);
    case gif::status::cancelled:
      return outcome::success(step_status::cancelled);
    case gif::status::need_input:
      return outcome::success(step_status::need_input);
    case gif::status::need_output:
      return outcome::success(step_status::need_output);
    case gif::status::frame:
      if (timing_) {
        auto const control = decoder_.current().control_;
        std::cout << progress().frames_ - 1 << '\t' << control.delay_cs_ << '\t'
                  << static_cast<unsigned>(control.disposal_) << '\n';
        if (!std::cout) { return outcome::fail({ errc::io_error, field::output }); }
      }
      break;
    case gif::status::yielded:
      break;
    }
    return outcome::success(step_status::yielded);
  }
};

class gif_command
{
  CLI::App *create_;
  CLI::App *read_;
  std::string input_;
  std::string output_;
  std::string palette_;
  std::uint16_t width_{};
  std::uint16_t height_{};
  std::uint16_t delay_{};
  std::optional<std::uint16_t> repeats_;
  std::optional<std::uint8_t> transparency_;
  unsigned disposal_{};
  std::size_t block_ = gif::encode_options{}.sub_block_bytes_;
  std::uint64_t limit_ = std::numeric_limits<std::uint64_t>::max();
  std::uint64_t frames_ = gif::limits{}.max_frames_;
  bool force_{};
  bool interlace_{};
  bool timing_{};

  auto load_palette(std::vector<image::rgba8> &entries) const -> result<void>
  {
    if (std::filesystem::exists(output_) && std::filesystem::equivalent(output_, palette_)) {
      return result<void>::fail({ errc::invalid_argument, field::output });
    }
    image_source source(palette_);
    if (!source.open()) { return result<void>::fail({ errc::io_error, field::input }); }
    auto const size = std::filesystem::file_size(palette_);
    constexpr std::uintmax_t max_colors = 256;
    if (size == 0 || size > max_colors * 3 || size % 3 != 0) {
      return result<void>::fail({ errc::invalid_argument, field::dictionary });
    }
    std::vector<std::byte> data;
    auto const loaded =
      load_raster(source, { .width_ = static_cast<std::uint32_t>(size / 3), .height_ = 1 }, size, data);
    if (!loaded.has_value()) { return loaded; }
    auto pending = std::span(data);
    while (!pending.empty()) {
      entries.push_back({ .red_ = std::to_integer<std::uint8_t>(pending.front()),
        .green_ = std::to_integer<std::uint8_t>(pending.subspan(1).front()),
        .blue_ = std::to_integer<std::uint8_t>(pending.subspan(2).front()) });
      pending = pending.subspan(3);
    }
    return result<void>::success();
  }

  auto create(image_source &source, temporary_output &output) const -> result<void>
  {
    std::vector<image::rgba8> entries;
    auto const palette = load_palette(entries);
    if (!palette.has_value()) { return palette; }
    auto const extent = std::filesystem::file_size(input_);
    image::layout const layout{ .width_ = width_, .height_ = height_, .order_ = image::order::indexed };
    auto const measured = image::measure(layout);
    if (auto const *error = measured.error_if()) { return result<void>::fail(*error); }
    auto const size = measured.value_if()->extent_;
    if (extent == 0 || extent % size != 0) { return result<void>::fail({ errc::invalid_argument, field::plain_size }); }
    if (extent > image::limits::default_pixels || extent / size > std::min(frames_, gif::limits{}.max_frames_)) {
      return result<void>::fail({ errc::capacity_exceeded, field::frame_count });
    }
    std::vector<std::byte> data;
    auto const loaded = load_image_bytes(source, static_cast<std::size_t>(extent), data);
    if (!loaded.has_value()) { return loaded; }
    gif::screen const screen{ .width_ = width_, .height_ = height_, .palette_ = entries, .repeats_ = repeats_ };
    gif::control const control{
      .delay_cs_ = delay_, .disposal_ = static_cast<gif::disposal>(disposal_), .transparent_ = transparency_
    };
    std::vector<gif::frame> frames;
    auto pending = std::span(data);
    while (!pending.empty()) {
      frames.push_back({ .raster_ = { .layout_ = layout, .pixels_ = pending.first(size), .palette_ = {} },
        .control_ = control,
        .interlaced_ = interlace_ });
      pending = pending.subspan(size);
    }
    return client::require_complete(gif::encode(screen,
      frames,
      output,
      { .limits_ = { .max_output_bytes_ = limit_, .max_frames_ = frames_ }, .sub_block_bytes_ = block_ }));
  }

  auto read(image_source &source, temporary_output &output) const -> result<void>
  {
    std::array<std::byte, gif::header_bytes> prefix{};
    auto const loaded = source.prefix(prefix);
    if (loaded.failed_) { return result<void>::fail({ errc::io_error, field::input }); }
    constexpr std::size_t workspace = image::limits::default_pixels;
    gif::limits const limits{ .max_output_bytes_ = limit_, .max_workspace_bytes_ = workspace, .max_frames_ = frames_ };
    auto const parsed = gif::inspect(std::span(prefix).first(loaded.count_), limits);
    if (auto const *error = parsed.error_if()) { return result<void>::fail(*error); }
    auto const size = parsed.value_if()->canvas_bytes_;
    std::vector<std::byte> canvas(size);
    std::vector<std::byte> previous(std::min(size, workspace - size));
    gif_reader reader;
    reader.timing_ = timing_;
    auto const started = reader.decoder_.reset(limits, canvas, previous);
    if (!started.has_value()) { return started; }
    auto const result = decode_image(reader, source, output);
    if (timing_) {
      std::cout.flush();
      if (!std::cout) { return dacoexec::result<void>::fail({ errc::io_error, field::output }); }
    }
    return result;
  }

public:
  explicit gif_command(CLI::App &app)
    : create_(app.add_subcommand("gif-create", "Encode consecutive indexed8 frames and an RGB8 palette")),
      read_(app.add_subcommand("gif-read", "Composite a GIF into consecutive packed RGBA8 frames"))
  {
    for (auto *command : { create_, read_ }) {
      command->add_option("input", input_)->required();
      command->add_option("output", output_)->required();
      command->add_option("--max-output-size", limit_);
      command->add_option("--max-frames", frames_);
      command->add_flag("--force", force_);
    }
    create_->add_option("--width", width_)->required();
    create_->add_option("--height", height_)->required();
    create_->add_option("--palette", palette_, "File of RGB8 triples")->required();
    create_->add_option("--transparent", transparency_, "Transparent palette index");
    create_->add_option("--delay", delay_, "Delay per frame in centiseconds");
    create_->add_option("--loop", repeats_, "Repeat count, zero for indefinite playback");
    create_->add_option("--disposal", disposal_, "0 unspecified, 1 keep, 2 background, 3 previous")
      ->check(CLI::Range(0, 3));
    create_->add_option("--sub-block-size", block_);
    create_->add_flag("--interlace", interlace_);
    read_->add_flag("--timing", timing_, "Print each index, delay in centiseconds and disposal method");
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
