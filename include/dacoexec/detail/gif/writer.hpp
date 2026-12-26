//! Indexed GIF89a writing. Code bits continue across data sub-blocks.
#ifndef DACOEXEC_DETAIL_GIF_WRITER_HPP
#define DACOEXEC_DETAIL_GIF_WRITER_HPP
#include <bit>
#include <dacoexec/detail/codec/encode_io.hpp>
#include <dacoexec/detail/gif/wire.hpp>
#include <dacoexec/detail/lzw/dictionary.hpp>
#include <stop_token>

namespace dacoexec::gif {
struct screen
{
  std::uint16_t width_{};
  std::uint16_t height_{};
  std::span<image::rgba8 const> palette_;
  std::uint8_t background_{};
  std::optional<std::uint16_t> repeats_;
};

struct frame
{
  image::view raster_;
  std::uint16_t left_{};
  std::uint16_t top_{};
  control control_{};
  bool interlaced_{};
};

struct encode_options
{
  limits limits_{};
  std::size_t sub_block_bytes_ = detail::gif::max_byte;
};
}// namespace dacoexec::gif

namespace dacoexec::detail::gif {
using dacoexec::gif::screen;
using dacoexec::gif::frame;
using dacoexec::gif::encode_options;
using color_table = std::span<image::rgba8 const>;

inline auto byte(unsigned value) noexcept -> std::byte { return static_cast<std::byte>(value & max_byte); }

inline void store(std::span<std::byte> data, std::size_t offset, std::uint16_t value) noexcept
{ std::ranges::copy(support::write_u16_le(value), data.subspan(offset).begin()); }

inline auto depth(color_table table) noexcept -> unsigned
{ return static_cast<unsigned>(std::bit_width(std::max<std::size_t>(2, table.size()) - 1)); }

inline auto transparency(std::optional<std::uint8_t> &index, color_table table) noexcept -> result<void>
{
  if (table.empty() || table.size() > palette_capacity || index >= table.size()) {
    return result<void>::fail({ errc::invalid_argument, field::dictionary });
  }
  std::size_t offset{};
  for (auto const &entry : table) {
    if (entry.alpha_ != max_byte) {
      if (entry.alpha_ != 0 || (index && *index != offset)) {
        return result<void>::fail({ errc::invalid_argument, field::flags });
      }
      index = static_cast<std::uint8_t>(offset);
    }
    ++offset;
  }
  return result<void>::success();
}

template<class Stream> class packer
{
  std::reference_wrapper<Stream> stream_;
  std::array<std::byte, palette_capacity> block_{};
  std::size_t count_{};
  std::size_t capacity_;
  unsigned bits_{};
  unsigned held_{};
  unsigned clear_;
  unsigned width_;
  unsigned next_;
  bool previous_{};

  auto flush() -> result<void>
  {
    if (count_ == 0) { return result<void>::success(); }
    block_.front() = byte(static_cast<unsigned>(count_));
    auto const size = count_ + 1;
    count_ = 0;
    return stream_.get().write(bytes(block_).first(size), 1);
  }

  auto append() -> result<void>
  {
    block_.at(++count_) = byte(bits_);
    bits_ >>= octet;
    if (count_ == capacity_) { return flush(); }
    return result<void>::success();
  }

  auto emit(unsigned code) -> result<void>
  {
    bits_ |= code << held_;
    held_ += width_;
    while (held_ >= octet) {
      held_ -= octet;
      auto const pushed = append();
      if (!pushed.has_value()) { return pushed; }
    }
    return result<void>::success();
  }

public:
  packer(std::size_t capacity, Stream &stream, unsigned minimum)
    : stream_(stream), capacity_(capacity), clear_(1U << minimum), width_(minimum + 1), next_(clear_ + 2)
  {}

  auto start() -> result<void> { return emit(clear_); }

  auto data(unsigned code) -> result<void>
  {
    auto const emitted = emit(code);
    if (!emitted.has_value()) { return emitted; }
    // Count extensions from the decoder's perspective, one phrase behind
    // the greedy parser. Freeze at 4096 until the next image.
    if (previous_ && next_ < lzw::code_count) { grow(width_, ++next_); }
    previous_ = true;
    return result<void>::success();
  }

  auto finish() -> result<void>
  {
    auto const end = emit(clear_ + 1);
    if (!end.has_value()) { return end; }
    if (held_ != 0) {
      auto const last = append();
      if (!last.has_value()) { return last; }
    }
    return flush();
  }
};

template<class Sink> class writer
{
  encode_statistics stats_{};
  std::reference_wrapper<Sink> sink_;
  encode_options options_;
  std::stop_token stop_;
  std::uint64_t metadata_{};

  // Once a terminator or trailer passes its stop check, commit the byte
  // and its statistics together even if the sink requests cancellation.
  auto commit(bytes data, std::size_t metadata) -> result<void>
  {
    if (metadata > options_.limits_.max_metadata_bytes_ - metadata_) {
      return result<void>::fail({ errc::capacity_exceeded, field::extra });
    }
    metadata_ += metadata;
    codec::encode_output output{ sink_.get(), options_.limits_.max_output_bytes_, stats_.output_bytes_ };
    return output.write(data);
  }

  auto record(bytes data) -> result<void> { return write(data, data.size()); }

  auto table(color_table entries) -> result<void>
  {
    if (entries.empty()) { return result<void>::success(); }
    std::array<std::byte, palette_capacity * 3> storage{};
    auto pending = std::span<std::byte>(storage);
    for (auto const &entry : entries) {
      std::array const rgb{ byte(entry.red_), byte(entry.green_), byte(entry.blue_) };
      std::ranges::copy(rgb, pending.begin());
      pending = pending.subspan(rgb.size());
    }
    return record(bytes(storage).first(3U << depth(entries)));
  }

  auto header(screen const &logical) -> result<void>
  {
    if (!logical.palette_.empty()) {
      if (logical.background_ >= logical.palette_.size()) {
        return result<void>::fail({ errc::invalid_argument, field::dictionary });
      }
      // Check the global table even when every frame overrides it locally.
      std::optional<std::uint8_t> transparent;
      auto const valid = transparency(transparent, logical.palette_);
      if (!valid.has_value()) { return valid; }
    }
    auto const measured = canvas_size(logical.width_, logical.height_, options_.limits_);
    if (auto const *error = measured.error_if()) { return result<void>::fail(*error); }
    std::array<std::byte, logical_size> data{};
    std::ranges::copy(std::as_bytes(std::span(version89)), data.begin());
    store(data, screen_at::width, logical.width_);
    store(data, screen_at::height, logical.height_);
    if (!logical.palette_.empty()) {
      data.at(screen_at::flags) = byte(palette_flag | full_resolution | (depth(logical.palette_) - 1));
    }
    data.at(screen_at::background) = byte(logical.background_);
    auto const sent = record(data);
    if (!sent.has_value()) { return sent; }
    auto const colors = table(logical.palette_);
    if (!colors.has_value() || !logical.repeats_) { return colors; }
    constexpr auto block_start = 3 + netscape.size();
    constexpr std::size_t loop_bytes = 5;
    std::array<std::byte, block_start + loop_bytes> repeat{};
    repeat.at(0) = byte(extension);
    repeat.at(1) = byte(application_label);
    repeat.at(2) = byte(netscape.size());
    std::ranges::copy(std::as_bytes(std::span(netscape)), std::span(repeat).subspan(3).begin());
    repeat.at(block_start) = byte(3);
    repeat.at(block_start + 1) = byte(1);
    store(repeat, block_start + 2, *logical.repeats_);
    return record(repeat);
  }

  auto description(frame const &item, unsigned minimum) -> result<void>
  {
    auto const &control = item.control_;
    auto const &raster = item.raster_;
    auto const &layout = raster.layout_;
    std::array<std::byte, control_size + 2> graphics{};
    graphics.at(0) = byte(extension);
    graphics.at(1) = byte(control_label);
    graphics.at(2) = byte(4);
    graphics.at(3) =
      byte((static_cast<unsigned>(control.disposal_) << 2U) | static_cast<unsigned>(control.transparent_.has_value()));
    store(graphics, 4, control.delay_cs_);
    graphics.at(control_size) = byte(control.transparent_.value_or(0));
    auto const sent = record(graphics);
    if (!sent.has_value()) { return sent; }
    std::array<std::byte, rectangle_size + 1> data{};
    data.front() = byte(descriptor);
    store(data, 1 + rectangle_at::left, item.left_);
    store(data, 1 + rectangle_at::top, item.top_);
    store(data, 1 + rectangle_at::width, static_cast<std::uint16_t>(layout.width_));
    store(data, 1 + rectangle_at::height, static_cast<std::uint16_t>(layout.height_));
    auto flags = item.interlaced_ ? interlace_flag : 0U;
    if (!raster.palette_.empty()) { flags |= palette_flag | (depth(raster.palette_) - 1); }
    data.back() = byte(flags);
    auto const described = record(data);
    if (!described.has_value()) { return described; }
    auto const table_status = table(raster.palette_);
    if (!table_status.has_value()) { return table_status; }
    return record(std::array{ byte(minimum) });
  }

  auto pixels(frame const &item, color_table entries, image::geometry const &geometry, unsigned minimum) -> result<void>
  {
    auto const &layout = item.raster_.layout_;
    packer packed(options_.sub_block_bytes_, *this, minimum);
    auto const started = packed.start();
    if (!started.has_value()) { return started; }
    lzw::encoder_dictionary dictionary((1U << minimum) + 2);
    rows order;
    for (std::size_t row = 0; row < layout.height_; ++row) {
      auto const data = item.raster_.pixels_.subspan(order.row_ * geometry.stride_, layout.width_);
      for (auto const index : data) {
        if (stop_.stop_requested()) { return result<void>::success(); }
        if (std::to_integer<unsigned>(index) >= entries.size()) {
          return result<void>::fail({ errc::invalid_argument, field::dictionary });
        }
        ++stats_.input_bytes_;
        if (auto const code = dictionary.push(index)) {
          auto const emitted = packed.data(*code);
          if (!emitted.has_value()) { return emitted; }
        }
      }
      order.advance(static_cast<std::uint16_t>(layout.height_), item.interlaced_);
    }
    if (auto const last = dictionary.pending()) {
      auto const emitted = packed.data(*last);
      if (!emitted.has_value()) { return emitted; }
    }
    auto const ended = packed.finish();
    if (!ended.has_value() || stop_.stop_requested()) { return ended; }
    auto const terminated = commit(std::array{ std::byte{} }, 1);
    if (terminated.has_value()) { ++stats_.frames_; }
    return terminated;
  }

  auto add(screen const &logical, frame item) -> result<void>
  {
    auto const &layout = item.raster_.layout_;
    if (item.control_.disposal_ > disposal::previous || layout.order_ != image::order::indexed || layout.depth_ != octet
        || layout.width_ > logical.width_ || layout.height_ > logical.height_
        || item.left_ + layout.width_ > logical.width_ || item.top_ + layout.height_ > logical.height_) {
      return result<void>::fail({ errc::invalid_argument, field::plain_size });
    }
    auto const measured = image::measure(layout, options_.limits_.image_);
    if (auto const *error = measured.error_if()) { return result<void>::fail(*error); }
    if (item.raster_.pixels_.size() < measured.value_if()->extent_) {
      return result<void>::fail({ errc::capacity_exceeded, field::input });
    }
    auto const size = std::uint64_t{ layout.width_ } * layout.height_;
    if (size > options_.limits_.max_input_bytes_ - stats_.input_bytes_) {
      return result<void>::fail({ errc::input_limit_exceeded, field::input });
    }
    auto const entries = item.raster_.palette_.empty() ? logical.palette_ : item.raster_.palette_;
    auto const valid = transparency(item.control_.transparent_, entries);
    if (!valid.has_value()) { return valid; }
    auto const minimum = std::max(2U, depth(entries));
    auto const described = description(item, minimum);
    if (!described.has_value()) { return described; }
    return pixels(item, entries, *measured.value_if(), minimum);
  }

public:
  writer(Sink &sink, encode_options options, std::stop_token stop)
    : sink_(sink), options_(options), stop_(std::move(stop))
  {}

  auto write(bytes data, std::size_t metadata) -> result<void>
  {
    if (stop_.stop_requested()) { return result<void>::success(); }
    return commit(data, metadata);
  }

  auto run(screen const &logical, std::span<frame const> frames) -> codec::encode_result
  {
    using result = codec::encode_result;
    if (frames.empty() || options_.sub_block_bytes_ == 0 || options_.sub_block_bytes_ >= palette_capacity) {
      return result::fail({ errc::invalid_argument, field::limits });
    }
    if (frames.size() > options_.limits_.max_frames_) {
      return result::fail({ errc::capacity_exceeded, field::frame_count });
    }
    if (stop_.stop_requested()) { return result::success(stats_); }
    auto const started = header(logical);
    if (auto const *error = started.error_if()) { return result::fail(*error); }
    for (auto const &item : frames) {
      if (stop_.stop_requested()) { return result::success(stats_); }
      auto const added = add(logical, item);
      if (auto const *error = added.error_if()) { return result::fail(*error); }
    }
    if (stop_.stop_requested()) { return result::success(stats_); }
    auto const end = commit(std::array{ byte(trailer) }, 1);
    if (auto const *error = end.error_if()) { return result::fail(*error); }
    stats_.status_ = encode_status::complete;
    return result::success(stats_);
  }
};
}// namespace dacoexec::detail::gif
#endif
