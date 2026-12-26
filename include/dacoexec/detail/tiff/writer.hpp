//! Deterministic seek-free TIFF directories with bounded per-page tables.
#ifndef DACOEXEC_DETAIL_TIFF_WRITER_HPP
#define DACOEXEC_DETAIL_TIFF_WRITER_HPP
#include <dacoexec/detail/codec/encode_io.hpp>
#include <dacoexec/detail/tiff/encode.hpp>
#include <functional>

namespace dacoexec::tiff {
inline constexpr unsigned default_rows = 64;

struct encode_options
{
  limits limits_{};
  byte_order order_ = byte_order::little;
  bool bigtiff_{};
  compression compression_ = compression::raw;
  std::uint32_t rows_ = default_rows;
  std::uint32_t tile_width_{};
  bool planar_{};
  bool predictor_{};
  bool white_zero_{};
};
}// namespace dacoexec::tiff

namespace dacoexec::detail::tiff {
// NOLINTBEGIN(cppcoreguidelines-avoid-magic-numbers,readability-magic-numbers) TIFF 6.0 and BigTIFF tag widths and
// offsets.
using dacoexec::tiff::encode_options;
using codec::encode_result;

struct member
{
  tag id_ = tag::width;
  type type_ = type::short_value;
  std::uint32_t count_{};
  std::uint32_t value_{};
  std::size_t offset_{};
};

struct ifd
{
  std::array<member, 16> fields_{};
  unsigned used_{};
  std::size_t size_{};
  std::size_t offsets_{};
  std::size_t sizes_{};
  std::size_t link_{};
  buffer bytes_;

  void add(tag key, type kind, std::uint32_t value, std::uint32_t count = 1) noexcept
  { fields_.at(used_++) = { .id_ = key, .type_ = kind, .count_ = count, .value_ = value }; }

  void describe(record const &data) noexcept
  {
    used_ = 0;
    auto const &spec = data.spec_;
    auto const &layout = spec.layout_;
    auto const &shape = data.shape_;
    auto const address = data.wire_.wide_ ? type::long8 : type::long_value;
    constexpr auto short_type = type::short_value;
    add(tag::width, type::long_value, layout.width_);
    add(tag::height, type::long_value, layout.height_);
    add(tag::bits, short_type, layout.depth_, shape.channels_);
    add(tag::method, short_type, static_cast<unsigned>(spec.compression_));
    auto const gray = spec.white_zero_ ? 0U : 1U;
    add(tag::photometric, short_type, shape.channels_ >= 3 ? 2U : gray);
    if (!shape.tiled_) { add(tag::strips, address, 0, shape.count_); }
    add(tag::channels, short_type, shape.channels_);
    if (!shape.tiled_) {
      add(tag::rows, type::long_value, spec.rows_);
      add(tag::strip_sizes, address, 0, shape.count_);
    }
    add(tag::resolution_x, type::rational, 1);
    add(tag::resolution_y, type::rational, 1);
    add(tag::planar, short_type, spec.planar_ ? 2U : 1U);
    add(tag::resolution_unit, short_type, 1);
    if (spec.predictor_) { add(tag::predictor, short_type, 2); }
    if (shape.tiled_) {
      add(tag::tile_width, type::long_value, spec.tile_width_);
      add(tag::tile_height, type::long_value, spec.rows_);
      add(tag::tiles, address, 0, shape.count_);
      add(tag::tile_sizes, address, 0, shape.count_);
    }
    if (shape.channels_ == 2 || shape.channels_ == 4) { add(tag::extra, short_type, 2); }
  }

  static auto field_size(member const &entry) noexcept -> std::uint64_t
  {
    unsigned width = 8;
    if (entry.type_ == type::short_value) { width = 2; }
    if (entry.type_ == type::long_value) { width = 4; }
    return std::uint64_t{ entry.count_ } * width;
  }

  auto prepare(wire encoding, std::uint64_t budget) noexcept -> status
  {
    auto const padding = encoding.alignment() - 1;
    link_ = encoding.count_size() + (encoding.tag_size() * used_);
    std::uint64_t next = link_ + encoding.offset_size();
    for (auto &entry : std::span(fields_).first(used_)) {
      auto const length = field_size(entry);
      if (length > encoding.offset_size()) {
        next = (next + padding) & ~std::uint64_t{ padding };
        if (next > std::numeric_limits<std::size_t>::max()) {
          return status::fail({ errc::numeric_overflow, field::extra });
        }
        entry.offset_ = static_cast<std::size_t>(next);
        next += length;
      }
    }
    next = (next + padding) & ~std::uint64_t{ padding };
    if (next > budget || next > bytes_.max_size()) { return status::fail({ errc::capacity_exceeded, field::extra }); }
    size_ = static_cast<std::size_t>(next);
    return status::success();
  }

  static void address(wire encoding, storage dest, std::uint64_t offset) noexcept
  {
    if (encoding.wide_) {
      encoding.put(dest, offset);
    } else {
      encoding.put(dest, static_cast<std::uint32_t>(offset));
    }
  }

  void fill(wire encoding, std::uint64_t base)
  {
    bytes_.assign(size_, std::byte{});
    auto const all = storage(bytes_);
    if (encoding.wide_) {
      encoding.put(all, std::uint64_t{ used_ });
    } else {
      encoding.put(all, static_cast<std::uint16_t>(used_));
    }
    std::size_t position = encoding.count_size();
    for (auto const &entry : std::span(fields_).first(used_)) {
      auto const item = all.subspan(position, encoding.tag_size());
      encoding.put(item, static_cast<std::uint16_t>(entry.id_));
      encoding.put(item.subspan(2), static_cast<std::uint16_t>(entry.type_));
      address(encoding, item.subspan(4), entry.count_);
      auto offset = position + 4 + encoding.offset_size();
      if (entry.offset_ != 0) {
        address(encoding, all.subspan(offset), base + entry.offset_);
        offset = entry.offset_;
      }
      auto const field = all.subspan(offset);
      if (entry.id_ == tag::strips || entry.id_ == tag::tiles) {
        offsets_ = offset;
      } else if (entry.id_ == tag::strip_sizes || entry.id_ == tag::tile_sizes) {
        sizes_ = offset;
      } else if (entry.type_ == type::rational) {
        encoding.put(field, entry.value_);
        encoding.put(field.subspan(4), std::uint32_t{ 1 });
      } else if (entry.type_ == type::short_value) {
        for (std::size_t i = 0; i < entry.count_; ++i) {
          encoding.put(field.subspan(i * 2), static_cast<std::uint16_t>(entry.value_));
        }
      } else {
        encoding.put(field, entry.value_);
      }
      position += encoding.tag_size();
    }
  }

  void block_entry(wire encoding, block const &current, std::uint64_t offset) noexcept
  {
    auto const displacement = std::size_t{ current.slot_ } * encoding.offset_size();
    address(encoding, storage(bytes_).subspan(offsets_ + displacement), offset);
    address(encoding, storage(bytes_).subspan(sizes_ + displacement), current.size_);
  }
};

template<class Sink> class writer
{
  encode_options options_;
  std::stop_token stop_;
  encode_statistics stats_{};
  std::reference_wrapper<Sink> sink_;
  record data_{};
  encoder encoder_;
  ifd table_;
  std::uint64_t metadata_{};
  std::uint64_t tags_{};
  std::uint64_t next_{};
  std::size_t padding_{};

  auto write(bytes input) -> status
  {
    codec::encode_output output{ sink_.get(), options_.limits_.max_output_bytes_, stats_.output_bytes_ };
    return output.write(input);
  }

  auto header() -> status
  {
    auto const encoding = data_.wire_;
    std::array<std::byte, 16> prefix{};
    prefix.front() = prefix.at(1) = encoding.order_ == byte_order::little ? std::byte{ 'I' } : std::byte{ 'M' };
    auto const dest = storage(prefix).first(encoding.header_size());
    encoding.put(dest.subspan(2), static_cast<std::uint16_t>(encoding.wide_ ? bigtiff : classic));
    if (encoding.wide_) { encoding.put(dest.subspan(4), std::uint16_t{ 8 }); }
    ifd::address(encoding, dest.subspan(encoding.offset_size()), encoding.header_size());
    return write(dest);
  }

  auto check(image::view view) -> status
  {
    auto policy = options_.limits_;
    policy.max_output_bytes_ = maximum;
    auto &spec = data_.spec_;
    spec = { .layout_ = view.layout_,
      .compression_ = options_.compression_,
      .rows_ = options_.rows_,
      .tile_width_ = options_.tile_width_,
      .planar_ = options_.planar_,
      .predictor_ = options_.predictor_,
      .white_zero_ = options_.white_zero_ };
    auto const measured = measure(spec, policy, data_.shape_);
    if (!measured.has_value()) { return measured; }
    auto const &shape = data_.shape_;
    if (view.pixels_.size() < shape.image_.extent_ || !view.palette_.empty()) {
      return status::fail({ errc::invalid_argument, field::input });
    }
    if (shape.image_.row_bytes_ * spec.layout_.height_ > policy.max_input_bytes_ - stats_.input_bytes_) {
      return status::fail({ errc::input_limit_exceeded, field::input });
    }
    table_.describe(data_);
    if (table_.used_ > policy.max_tags_ - tags_) {
      return status::fail({ errc::capacity_exceeded, field::table_count });
    }
    tags_ += table_.used_;
    if (metadata_ > policy.max_metadata_bytes_) { return status::fail({ errc::capacity_exceeded, field::extra }); }
    auto const prepared = table_.prepare(data_.wire_, policy.max_metadata_bytes_ - metadata_);
    if (!prepared.has_value()) { return prepared; }
    metadata_ += table_.size_;
    return status::success();
  }

  auto reserve(std::uint64_t size) noexcept -> status
  {
    auto const max = data_.wire_.wide_ ? maximum : std::uint64_t{ max_long };
    if (size > max - next_) { return status::fail({ errc::numeric_overflow, field::output }); }
    next_ += size;
    if (next_ > options_.limits_.max_output_bytes_) {
      return status::fail({ errc::output_limit_exceeded, field::output });
    }
    return status::success();
  }

  auto plan(image::view view, bool last) -> status
  {
    auto const checked = check(view);
    if (!checked.has_value()) { return checked; }
    auto const encoding = data_.wire_;
    auto const base = next_;
    auto const reserved = reserve(table_.size_);
    if (!reserved.has_value()) { return reserved; }
    table_.fill(encoding, base);
    for (unsigned i = 0; i < data_.shape_.count_; ++i) {
      if (stop_.stop_requested()) { return status::success(); }
      auto current = data_.shape_.at(i, data_.spec_);
      if (data_.spec_.compression_ != compression::raw) {
        auto const encoded = encoder_.encode(data_, current, view.pixels_, stop_);
        if (!encoded.has_value() || stop_.stop_requested()) { return encoded; }
        current.size_ = encoder_.encoded_.size();
      }
      auto const offset = next_;
      auto const extent = reserve(current.size_);
      if (!extent.has_value()) { return extent; }
      table_.block_entry(encoding, current, offset);
    }
    padding_ = 0;
    if (!last) {
      auto const align = encoding.alignment();
      padding_ = static_cast<unsigned>((align - (next_ % align)) % align);
      auto const padded = reserve(padding_);
      if (!padded.has_value()) { return padded; }
      ifd::address(encoding, storage(table_.bytes_).subspan(table_.link_), next_);
    }
    return status::success();
  }

  auto publish(image::view view) -> status
  {
    if (stats_.frames_ == 0) {
      auto const prefix = header();
      if (!prefix.has_value() || stop_.stop_requested()) { return prefix; }
    }
    auto const directory = write(table_.bytes_);
    if (!directory.has_value()) { return directory; }
    auto const &shape = data_.shape_;
    for (unsigned i = 0; i < shape.count_; ++i) {
      if (stop_.stop_requested()) { return status::success(); }
      auto const current = shape.at(i, data_.spec_);
      auto const encoded = encoder_.encode(data_, current, view.pixels_, stop_);
      if (!encoded.has_value() || stop_.stop_requested()) { return encoded; }
      auto const width = data_.wire_.offset_size();
      auto const planned = bytes(table_.bytes_).subspan(table_.sizes_ + (std::size_t{ current.slot_ } * width));
      if (data_.wire_.number(planned, width) != encoder_.encoded_.size()) {
        return status::fail({ errc::invalid_argument, field::input });
      }
      auto const block = write(encoder_.encoded_);
      if (!block.has_value()) { return block; }
      ++stats_.blocks_;
      auto const visible = std::min(shape.width_, view.layout_.width_ - current.left_);
      auto const rows = std::min(shape.rows_, view.layout_.height_ - current.top_);
      auto const bits = std::uint64_t{ visible } * shape.components_ * view.layout_.depth_;
      stats_.input_bytes_ += ((bits + octet - 1) / octet) * rows;
    }
    ++stats_.frames_;
    if (padding_ == 0 || stop_.stop_requested()) { return status::success(); }
    constexpr std::array<std::byte, 8> zeroes{};
    return write(bytes(zeroes).first(padding_));
  }

public:
  writer(Sink &sink, encode_options options, std::stop_token stop)
    : options_(options), stop_(std::move(stop)), sink_(sink),
      data_{ .wire_ = { .order_ = options.order_, .wide_ = options.bigtiff_ } }, metadata_(data_.wire_.header_size()),
      next_(metadata_)
  {}

  auto encode(std::span<image::view const> pages) -> encode_result
  {
    if (pages.empty() || options_.order_ > byte_order::big || options_.limits_.max_pages_ > page_capacity) {
      return encode_result::fail({ errc::invalid_argument, field::limits });
    }
    if (pages.size() > options_.limits_.max_pages_) {
      return encode_result::fail({ errc::capacity_exceeded, field::frame_count });
    }
    // A callback may rebind the caller's views. Their pixel storage remains borrowed.
    std::vector<image::view> const inputs(pages.begin(), pages.end());
    for (auto const &input : inputs) {
      if (stop_.stop_requested()) { return encode_result::success(stats_); }
      auto const planned = plan(input, stats_.frames_ + 1 == inputs.size());
      if (auto const *bad = planned.error_if()) { return encode_result::fail(*bad); }
      if (stop_.stop_requested()) { return encode_result::success(stats_); }
      auto const published = publish(input);
      if (auto const *bad = published.error_if()) { return encode_result::fail(*bad); }
    }
    if (!stop_.stop_requested()) { stats_.status_ = encode_status::complete; }
    return encode_result::success(stats_);
  }
};

// NOLINTEND(cppcoreguidelines-avoid-magic-numbers,readability-magic-numbers)
}// namespace dacoexec::detail::tiff
#endif
