#ifndef DACOEXEC_CLI_IMAGE_IO_HPP
#define DACOEXEC_CLI_IMAGE_IO_HPP

#include "../decoder_driver.hpp"
#include "archive_io.hpp"
#include "temporary_output.hpp"
#include <dacoexec/decoder.hpp>
#include <dacoexec/image.hpp>
#include <dacoexec/result.hpp>
#include <filesystem>
#include <ios>
#include <span>
#include <vector>

namespace dacoexec::cli {
class image_source
{
  file_source file_;
  std::uint64_t cursor_ = 0;

public:
  explicit image_source(std::filesystem::path const &path) : file_(path) {}

  [[nodiscard]] auto open() const noexcept -> bool { return file_.open(); }

  auto prefix(std::span<std::byte> page) -> read_result { return file_(0, page); }

  auto read(std::span<std::byte> page) -> std::size_t
  {
    auto const loaded = file_(cursor_, page);
    if (loaded.failed_) { throw std::ios_base::failure("Image input failed"); }
    cursor_ += loaded.count_;
    return loaded.count_;
  }
};

inline auto load_image_bytes(image_source &source, std::size_t extent, std::vector<std::byte> &storage) -> result<void>
{
  storage.resize(extent);
  std::span page(storage);
  while (!page.empty()) {
    auto const count = source.read(page);
    if (count == 0) { return result<void>::fail({ errc::truncated_input, field::input }); }
    page = page.subspan(count);
  }
  std::byte extra{};
  if (source.read(std::span(&extra, 1)) != 0) {
    return result<void>::fail({ errc::invalid_argument, field::plain_size });
  }
  return result<void>::success();
}

inline auto
  load_raster(image_source &source, image::layout const &layout, std::uintmax_t extent, std::vector<std::byte> &storage)
    -> result<void>
{
  auto const measured = image::measure(layout);
  if (auto const *error = measured.error_if()) { return result<void>::fail(*error); }
  if (measured.value_if()->extent_ != extent) {
    return result<void>::fail({ errc::invalid_argument, field::plain_size });
  }
  return load_image_bytes(source, measured.value_if()->extent_, storage);
}

inline auto decode_image(auto &decoder, image_source &source, temporary_output &output) -> result<void>
{
  auto const status = client::drive(decoder, source, output);
  if (auto const *error = status.error_if()) { return result<void>::fail(*error); }
  if (*status.value_if() != step_status::done) { return result<void>::fail({ errc::invalid_state, field::session }); }
  return result<void>::success();
}

inline auto process_image(std::filesystem::path const &input,
  std::filesystem::path const &destination,
  bool force,
  auto operation) -> result<void>
{
  if (std::filesystem::exists(destination) && (!force || std::filesystem::equivalent(input, destination))) {
    return result<void>::fail({ errc::invalid_argument, field::output });
  }
  image_source source(input);
  if (!source.open()) { return result<void>::fail({ errc::io_error, field::input }); }
  temporary_output output(destination);
  auto const status = operation(source, output);
  if (!status.has_value()) { return status; }
  return output.publish(destination, force);
}
}// namespace dacoexec::cli
#endif
