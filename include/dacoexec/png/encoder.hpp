//! Native static PNG writer for an explicitly described raster.
#ifndef DACOEXEC_PNG_ENCODER_HPP
#define DACOEXEC_PNG_ENCODER_HPP
#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <dacoexec/detail/codec/encode_io.hpp>
#include <dacoexec/detail/png/raster.hpp>
#include <dacoexec/detail/png/wire.hpp>
#include <dacoexec/detail/support/big_endian.hpp>
#include <dacoexec/detail/support/crc32.hpp>
#include <dacoexec/encoder.hpp>
#include <dacoexec/image.hpp>
#include <dacoexec/zlib/encoder.hpp>
#include <functional>
#include <optional>
#include <span>
#include <stop_token>
#include <type_traits>
#include <utility>
#include <vector>

namespace dacoexec::png {
struct encode_options
{
  static constexpr std::size_t default_idat_bytes = 32768;
  limits limits_{};
  filter filter_ = filter::paeth;
  bool interlaced_{};
  std::size_t idat_bytes_ = default_idat_bytes;
  std::optional<transparent_sample> transparency_;
};
}// namespace dacoexec::png

namespace dacoexec::detail::png {
using dacoexec::png::encode_options;
using encoded = codec::encode_result;

inline auto color_code(image::order order) noexcept -> std::byte
{
  switch (order) {
  case image::order::gray:
    return std::byte{ gray };
  case image::order::gray_alpha:
    return std::byte{ gray_alpha };
  case image::order::rgba:
    return std::byte{ rgba };
  case image::order::indexed:
    return std::byte{ indexed };
  default:
    return std::byte{ rgb };
  }
}

inline auto valid_colors(image::view const &input, encode_options const &options) noexcept -> bool
{
  auto const order = input.layout_.order_;
  auto const depth = input.layout_.depth_;
  auto const count = input.palette_.size();
  if (order == image::order::indexed) { return count != 0 && count <= (1U << depth) && !options.transparency_; }
  if (count != 0U) { return false; }
  if (!options.transparency_) { return true; }
  auto const &key = *options.transparency_;
  if (std::max({ key.red_or_gray_, key.green_, key.blue_ }) >= (1U << depth)) { return false; }
  return order == image::order::rgb || (order == image::order::gray && (key.green_ == 0U) && (key.blue_ == 0U));
}

class row_source
{
  image::view input_;
  image::geometry geometry_;
  rows scan_{};
  filter mode_;
  std::vector<std::byte> previous_;
  std::vector<std::byte> current_;
  std::vector<std::byte> filtered_;
  std::size_t offset_{};
  std::size_t available_{};
  bool invalid_{};
  std::uint64_t consumed_{};

  auto prepare() -> bool
  {
    auto const line = input_.pixels_.subspan(scan_.line() * geometry_.stride_, geometry_.row_bytes_);
    auto row = page(current_).first(scan_.size_);
    auto const &pass = passes.at(scan_.pass_);
    if (scan_.pass_ == single_pass) {
      std::ranges::copy(line, row.begin());
    } else {
      std::ranges::fill(row, std::byte{});
      for (std::size_t pos = 0; pos < scan_.width_; ++pos) {
        auto const source = pass.start_x_ + (pos * pass.step_x_);
        move_pixel(line, source, row, pos, scan_.bits_);
        // The leftmost sample in each packed byte is always visited first
        // by Adam7. Count it once even when later passes revisit that byte.
        if (scan_.bits_ < octet && source % (octet / scan_.bits_) == 0) { ++consumed_; }
      }
    }
    if (scan_.pass_ == single_pass || scan_.bits_ >= octet) { consumed_ += scan_.size_; }
    if (input_.layout_.order_ == image::order::indexed) {
      for (std::size_t pos = 0; pos < scan_.width_; ++pos) {
        if (packed(row, pos, scan_.bits_) >= input_.palette_.size()) {
          invalid_ = true;
          return false;
        }
      }
    }
    auto const previous = (scan_.row_ != 0U) ? bytes(previous_).first(scan_.size_) : bytes{};
    filtered_.front() = static_cast<std::byte>(mode_);
    for (std::size_t pos = 0; pos < row.size(); ++pos) {
      auto const value =
        std::to_integer<int>(row.subspan(pos).front()) - predictor(mode_, row, pos, previous, scan_.distance_);
      filtered_.at(pos + 1) = static_cast<std::byte>(value);
    }
    previous_.swap(current_);
    offset_ = 0;
    available_ = scan_.size_ + 1;
    scan_.next(input_.layout_);
    return true;
  }

public:
  row_source(image::view input, image::geometry geometry, header const &info, filter mode)
    : input_(input), geometry_(geometry), mode_(mode), previous_(info.row_bytes_), current_(info.row_bytes_),
      filtered_(info.row_bytes_ + 1)
  { scan_.reset(info); }

  auto operator()(page output) -> read_result
  {
    if ((available_ == 0U) && !prepare()) { return { .failed_ = true }; }
    auto const count = std::min(available_, output.size());
    std::ranges::copy(bytes(filtered_).subspan(offset_, count), output.begin());
    offset_ += count;
    available_ -= count;
    return { .count_ = count, .final_ = (available_ == 0U) && scan_.done() };
  }

  [[nodiscard]] auto consumed() const noexcept -> std::uint64_t { return consumed_; }

  [[nodiscard]] auto invalid() const noexcept -> bool { return invalid_; }
};

template<encode_sink Sink> class writer
{
  encode_options options_;
  encode_statistics stats_{};
  std::reference_wrapper<Sink> sink_;
  std::stop_token stop_;
  std::uint64_t metadata_{};
  std::vector<std::byte> buffer_;
  std::size_t used_{};

  auto write(bytes data) -> result<void>
  {
    if (stop_.stop_requested()) { return result<void>::success(); }
    codec::encode_output<Sink> output(sink_.get(), options_.limits_.max_output_bytes_, stats_.output_bytes_);
    return output.write(data);
  }

  auto chunk(std::uint32_t tag, bytes data) -> result<void>
  {
    auto const &limits = options_.limits_;
    if (stats_.blocks_ >= limits.max_chunks_) {
      return result<void>::fail({ errc::capacity_exceeded, field::block_count });
    }
    if (tag == plte || tag == trns) {
      if (data.size() > limits.max_metadata_bytes_ - metadata_) {
        return result<void>::fail({ errc::capacity_exceeded, field::extra });
      }
      metadata_ += data.size();
    }
    auto const type = support::write_be(tag);
    auto const crc = support::extend_crc32(support::crc32(type), data);
    auto status = write(support::write_be(static_cast<std::uint32_t>(data.size())));
    if (status.has_value()) { status = write(type); }
    if (status.has_value()) { status = write(data); }
    if (status.has_value()) { status = write(support::write_be(crc)); }
    if (status.has_value() && !stop_.stop_requested()) { ++stats_.blocks_; }
    return status;
  }

  auto start(image::layout const &layout) -> result<void>
  {
    std::array<std::byte, header_data> body{};
    std::ranges::copy(support::write_be(layout.width_), body.begin());
    std::ranges::copy(support::write_be(layout.height_), page(body).subspan(4).begin());
    body.at(depth_position) = static_cast<std::byte>(layout.depth_);
    body.at(color_position) = color_code(layout.order_);
    body.at(interlace_position) = static_cast<std::byte>(options_.interlaced_);
    auto const status = write(signature);
    return status.has_value() ? chunk(ihdr, body) : status;
  }

  auto colors(std::span<image::rgba8 const> palette, image::order order) -> result<void>
  {
    if (options_.transparency_) {
      auto const &key = *options_.transparency_;
      std::array<std::byte, rgb_key_size> data{};
      std::ranges::copy(support::write_be(key.red_or_gray_), data.begin());
      std::ranges::copy(support::write_be(key.green_), page(data).subspan(2).begin());
      std::ranges::copy(support::write_be(key.blue_), page(data).subspan(4).begin());
      return chunk(trns, bytes(data).first(order == image::order::gray ? 2 : rgb_key_size));
    }
    if (palette.empty()) { return result<void>::success(); }
    std::array<std::byte, palette_capacity * 3> data{};
    std::array<std::byte, palette_capacity> alpha{};
    std::size_t count = 0;
    for (std::size_t index = 0; index < palette.size(); ++index) {
      auto const &color = palette.subspan(index).front();
      data.at(index * 3) = static_cast<std::byte>(color.red_);
      data.at((index * 3) + 1) = static_cast<std::byte>(color.green_);
      data.at((index * 3) + 2) = static_cast<std::byte>(color.blue_);
      alpha.at(index) = static_cast<std::byte>(color.alpha_);
      if (color.alpha_ != std::numeric_limits<std::uint8_t>::max()) { count = index + 1; }
    }
    auto const status = chunk(plte, bytes(data).first(palette.size() * 3));
    return status.has_value() && count ? chunk(trns, bytes(alpha).first(count)) : status;
  }

  auto buffer(bytes data) -> result<void>
  {
    while (!data.empty() && !stop_.stop_requested()) {
      auto const count = std::min(data.size(), buffer_.size() - used_);
      std::ranges::copy(data.first(count), page(buffer_).subspan(used_).begin());
      used_ += count;
      data = data.subspan(count);
      if (used_ == buffer_.size()) {
        auto const sent = chunk(idat, buffer_);
        if (!sent.has_value()) { return sent; }
        used_ = 0;
      }
    }
    return result<void>::success();
  }

  auto compress(row_source &rows, header const &info) -> result<void>
  {
    std::optional<failure> error;
    auto emit = [&](bytes part) -> write_result {
      auto const sent = buffer(part);
      if (!sent.has_value()) {
        error = *sent.error_if();
        return { .failed_ = true };
      }
      return { .accepted_ = part.size() };
    };
    auto const status = dacoexec::zlib::encode(rows, emit, { .max_input_bytes_ = info.filtered_bytes_ }, stop_);
    stats_.input_bytes_ = rows.consumed();
    if (rows.invalid()) { return result<void>::fail({ errc::invalid_argument, field::alphabet }); }
    if (error) { return result<void>::fail(*error); }
    if (auto const *problem = status.error_if()) { return result<void>::fail(*problem); }
    if (stop_.stop_requested()) { return result<void>::success(); }
    if (used_ != 0U) { return chunk(idat, bytes(buffer_).first(used_)); }
    return result<void>::success();
  }

public:
  writer(Sink &sink, encode_options const &options, std::stop_token stop)
    : options_(options), sink_(sink), stop_(std::move(stop))
  {}

  auto run(image::view const &view) -> encoded
  {
    if (stop_.stop_requested()) { return encoded::success(stats_); }
    // A sink may rebind the caller's view while accepting the signature.
    // Use the same descriptor for validation, palette output and every row.
    auto const input = view;
    auto const &limits = options_.limits_;
    auto const geometry = image::measure(input.layout_, limits.image_);
    if (auto const *error = geometry.error_if()) { return encoded::fail(*error); }
    auto const description = describe(input.layout_, options_.interlaced_, limits);
    if (auto const *error = description.error_if()) { return encoded::fail(*error); }
    auto const &info = *description.value_if();
    if (input.pixels_.size() < geometry.value_if()->extent_ || !valid_colors(input, options_)) {
      return encoded::fail({ errc::invalid_argument, field::input });
    }
    if ((options_.idat_bytes_ == 0U) || options_.idat_bytes_ > maximum || options_.filter_ > filter::paeth) {
      return encoded::fail({ errc::invalid_argument, field::limits });
    }
    if (info.pixel_bytes_ > limits.max_input_bytes_) {
      return encoded::fail({ errc::input_limit_exceeded, field::input });
    }
    if (options_.idat_bytes_ >= limits.max_workspace_bytes_
        || info.row_bytes_ > (limits.max_workspace_bytes_ - options_.idat_bytes_ - 1) / 3) {
      return encoded::fail({ errc::capacity_exceeded, field::workspace });
    }
    auto status = start(info.layout_);
    if (status.has_value() && !stop_.stop_requested()) { status = colors(input.palette_, info.layout_.order_); }
    if (status.has_value() && !stop_.stop_requested()) {
      buffer_.resize(options_.idat_bytes_);
      row_source source(input, *geometry.value_if(), info, options_.filter_);
      status = compress(source, info);
    }
    if (status.has_value() && !stop_.stop_requested()) { status = chunk(iend, {}); }
    if (auto const *error = status.error_if()) { return encoded::fail(*error); }
    if (!stop_.stop_requested()) {
      stats_.frames_ = 1;
      stats_.status_ = encode_status::complete;
    }
    return encoded::success(stats_);
  }
};
}// namespace dacoexec::detail::png

namespace dacoexec::png {
template<encode_sink Sink>
// NOLINTBEGIN(cppcoreguidelines-missing-std-forward) Borrow even temporary callbacks as lvalues.
[[nodiscard]] auto
  encode(image::view const &input, Sink &&sink, encode_options const &options = {}, std::stop_token const &stop = {})
    -> result<encode_statistics>
{
  detail::png::writer<std::remove_reference_t<Sink>> writer(sink, options, stop);
  return writer.run(input);
}

// NOLINTEND(cppcoreguidelines-missing-std-forward)
}// namespace dacoexec::png
#endif
