//! Native QOI writer with checked input geometry and nonseekable output.
#ifndef DACOEXEC_QOI_HPP
#define DACOEXEC_QOI_HPP
#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <dacoexec/detail/codec/encode_io.hpp>
#include <dacoexec/detail/support/big_endian.hpp>
#include <dacoexec/encoder.hpp>// IWYU pragma: export
#include <dacoexec/qoi_decoder.hpp>// IWYU pragma: export
#include <functional>
#include <limits>
#include <span>
#include <stop_token>
#include <type_traits>
#include <utility>

namespace dacoexec::qoi {
struct encode_options
{
  limits limits_{};
  colorspace colorspace_ = colorspace::srgb;
};
}// namespace dacoexec::qoi

namespace dacoexec::detail::qoi {
inline auto file_header(image::layout const &layout, dacoexec::qoi::colorspace space) noexcept
  -> std::array<std::byte, dacoexec::qoi::header_bytes>
{
  std::array<std::byte, dacoexec::qoi::header_bytes> header{};
  std::ranges::copy(magic, header.begin());
  std::ranges::copy(support::write_be(layout.width_), page(header).subspan(width_position).begin());
  std::ranges::copy(support::write_be(layout.height_), page(header).subspan(height_position).begin());
  header.at(channels_position) = static_cast<std::byte>(image::channels(layout.order_));
  header.at(space_position) = static_cast<std::byte>(space);
  return header;
}

struct packet
{
  std::array<std::byte, size(rgba)> data_{};
  std::size_t count_ = 1;

  explicit packet(unsigned tag) noexcept { data_.front() = static_cast<std::byte>(tag); }

  [[nodiscard]] auto view() const noexcept -> bytes { return bytes(data_).first(count_); }
};

inline auto literal(pixel color, bool alpha) noexcept -> packet
{
  packet body(alpha ? rgba : rgb);
  body.count_ = size(alpha ? rgba : rgb);
  std::ranges::copy(components(color), page(body.data_).subspan(1).begin());
  return body;
}

inline auto difference(std::uint8_t current, std::uint8_t previous, unsigned bias) noexcept -> unsigned
{
  // Bias in the byte domain before testing the unsigned code range. This
  // handles both 255 -> 0 and 0 -> 255 without signed narrowing.
  return static_cast<std::uint8_t>(current + bias - previous);
}

inline auto changed(pixel color, pixel previous) noexcept -> packet
{
  if (color.alpha_ != previous.alpha_) { return literal(color, true); }
  auto const red = difference(color.red_, previous.red_, diff_bias);
  auto const green = difference(color.green_, previous.green_, diff_bias);
  auto const blue = difference(color.blue_, previous.blue_, diff_bias);
  if (std::max({ red, green, blue }) <= diff_mask) { return packet(diff | (red << nibble) | (green << 2U) | blue); }
  auto const base = difference(color.green_, previous.green_, luma_bias);
  auto const first = static_cast<std::uint8_t>(red + relative_bias - green);
  auto const last = static_cast<std::uint8_t>(blue + relative_bias - green);
  if (base < index_size && first <= nibble_mask && last <= nibble_mask) {
    packet body(luma | base);
    body.data_.at(1) = static_cast<std::byte>((static_cast<unsigned>(first) << nibble) | static_cast<unsigned>(last));
    body.count_ = 2;
    return body;
  }
  return literal(color, false);
}

template<encode_sink Sink> class writer
{
  codec::encode_output<Sink> output_;
  table cache_{};
  pixel previous_{};
  unsigned copies_{};
  std::stop_token stop_;
  std::reference_wrapper<encode_statistics> stats_;

  auto flush() -> result<void>
  {
    if (copies_ == 0) { return result<void>::success(); }
    packet const body(run | (copies_ - 1));
    copies_ = 0;
    return send(body);
  }

  auto send(packet const &body) -> result<void>
  {
    auto const status = output_.write(body.view());
    if (status.has_value()) { ++stats_.get().blocks_; }
    return status;
  }

  auto append(pixel color) -> result<void>
  {
    auto &entry = cache_.at(slot(color));
    if (color == previous_) {
      entry = color;
      ++copies_;
      return copies_ == max_run ? flush() : result<void>::success();
    }
    auto const status = flush();
    if (!status.has_value() || stop_.stop_requested()) { return status; }
    auto const body = entry == color ? packet(static_cast<unsigned>(slot(color))) : changed(color, previous_);
    entry = color;
    previous_ = color;
    return send(body);
  }

public:
  writer(Sink &sink, std::uint64_t limit, encode_statistics &stats, std::stop_token stop)
    : output_(sink, limit, stats.output_bytes_), stop_(std::move(stop)), stats_(stats)
  { cache_.fill(pixel{ .alpha_ = 0 }); }

  auto write(image::view const &input, image::geometry const &geometry, dacoexec::qoi::colorspace space) -> result<void>
  {
    auto const channels = image::channels(input.layout_.order_);
    auto status = output_.write(file_header(input.layout_, space));
    for (std::size_t row = 0; row < input.layout_.height_ && status.has_value() && !stop_.stop_requested(); ++row) {
      auto line = input.pixels_.subspan(row * geometry.stride_, geometry.row_bytes_);
      while (!line.empty() && status.has_value() && !stop_.stop_requested()) {
        auto const color = read_color(line.first(channels), std::numeric_limits<std::uint8_t>::max());
        line = line.subspan(channels);
        stats_.get().input_bytes_ += channels;
        status = append(color);
      }
    }
    if (status.has_value() && !stop_.stop_requested()) { status = flush(); }
    if (status.has_value() && !stop_.stop_requested()) { status = output_.write(marker); }
    if (status.has_value() && !stop_.stop_requested()) {
      stats_.get().frames_ = 1;
      stats_.get().status_ = encode_status::complete;
    }
    return status;
  }
};
}// namespace dacoexec::detail::qoi

namespace dacoexec::qoi {
template<encode_sink Sink>
// NOLINTBEGIN(cppcoreguidelines-missing-std-forward) Borrow even temporary callbacks as lvalues.
[[nodiscard]] auto
  encode(image::view const &view, Sink &&sink, encode_options const &options = {}, std::stop_token const &stop = {})
    -> result<encode_statistics>
{
  using outcome = result<encode_statistics>;
  encode_statistics stats{};
  if (stop.stop_requested()) { return outcome::success(stats); }
  auto const input = view;
  auto const &layout = input.layout_;
  if ((layout.order_ != image::order::rgb && layout.order_ != image::order::rgba) || layout.depth_ != detail::qoi::octet
      || !input.palette_.empty() || options.colorspace_ > colorspace::linear) {
    return outcome::fail({ errc::invalid_argument, field::method });
  }
  auto const &policy = options.limits_;
  auto const measure = image::measure(layout, policy.image_);
  if (auto const *error = measure.error_if()) { return outcome::fail(*error); }
  auto const &geometry = *measure.value_if();
  if (input.pixels_.size() < geometry.extent_) { return outcome::fail({ errc::invalid_argument, field::input }); }
  if (geometry.row_bytes_ * layout.height_ > policy.max_input_bytes_) {
    return outcome::fail({ errc::input_limit_exceeded, field::input });
  }
  detail::qoi::writer<std::remove_reference_t<Sink>> writer(sink, policy.max_output_bytes_, stats, stop);
  auto const status = writer.write(input, geometry, options.colorspace_);
  if (auto const *error = status.error_if()) { return outcome::fail(*error); }
  return outcome::success(stats);
}

// NOLINTEND(cppcoreguidelines-missing-std-forward)
}// namespace dacoexec::qoi
#endif
