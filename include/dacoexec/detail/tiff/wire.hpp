//! Classic TIFF and BigTIFF field widths, raster blocks and byte order.
#ifndef DACOEXEC_DETAIL_TIFF_WIRE_HPP
#define DACOEXEC_DETAIL_TIFF_WIRE_HPP
#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <dacoexec/detail/support/big_endian.hpp>
#include <dacoexec/detail/support/endian.hpp>
#include <dacoexec/detail/support/range.hpp>
#include <dacoexec/image.hpp>
#include <limits>
#include <span>

namespace dacoexec::tiff {
enum class byte_order : std::uint8_t { little, big };
enum class compression : std::uint16_t { raw = 1, lzw = 5, deflate = 8, packbits = 32773, old_deflate = 32946 };
enum class index_status : std::uint8_t { page, yielded, done, cancelled };
inline constexpr unsigned page_capacity = 1024;

struct limits
{
  image::limits image_{};
  std::uint64_t max_input_bytes_ = std::numeric_limits<std::uint64_t>::max();
  std::uint64_t max_output_bytes_ = std::numeric_limits<std::uint64_t>::max();
  std::uint64_t max_metadata_bytes_ = std::numeric_limits<std::uint64_t>::max();
  std::uint64_t max_expanded_bytes_ = std::numeric_limits<std::uint64_t>::max();
  std::size_t max_workspace_bytes_ = image::limits::default_pixels;
  unsigned max_pages_ = page_capacity;
  unsigned max_tags_ = 4096;
  unsigned max_blocks_ = 1U << 20U;
};

struct format
{
  image::layout layout_{};
  compression compression_ = compression::raw;
  std::uint32_t rows_{};
  std::uint32_t tile_width_{};// Zero denotes strips. Otherwise rows_ is the tile height.
  bool planar_{};
  bool predictor_{};
  bool white_zero_{};
  constexpr auto operator==(format const &) const noexcept -> bool = default;
};
}// namespace dacoexec::tiff

namespace dacoexec::detail::tiff {
// NOLINTBEGIN(cppcoreguidelines-avoid-magic-numbers,readability-magic-numbers) TIFF 6.0 and BigTIFF tag widths and
// offsets.
using dacoexec::tiff::limits;
using dacoexec::tiff::format;
using dacoexec::tiff::byte_order;
using dacoexec::tiff::compression;
using dacoexec::tiff::index_status;
using dacoexec::tiff::page_capacity;
using support::contains_range;
using support::at_byte;
using bytes = std::span<std::byte const>;
using storage = std::span<std::byte>;
using status = result<void>;
inline constexpr auto maximum = std::numeric_limits<std::uint64_t>::max();
inline constexpr auto max_long = std::numeric_limits<std::uint32_t>::max();
inline constexpr unsigned octet = support::bits_per_byte;
inline constexpr unsigned tile_unit = 16;
inline constexpr unsigned classic = 42;
inline constexpr unsigned bigtiff = 43;

enum class tag : std::uint16_t {
  none = 0,
  width = 256,
  height = 257,
  bits = 258,
  method = 259,
  photometric = 262,
  fill_order = 266,
  strips = 273,
  orientation = 274,
  channels = 277,
  rows = 278,
  strip_sizes = 279,
  resolution_x = 282,
  resolution_y = 283,
  planar = 284,
  resolution_unit = 296,
  predictor = 317,
  tile_width = 322,
  tile_height = 323,
  tiles = 324,
  tile_sizes = 325,
  extra = 338,
  sample_format = 339
};
enum class type : std::uint8_t { none = 0, short_value = 3, long_value = 4, rational = 5, long8 = 16 };

constexpr auto sample_order(unsigned channels) noexcept -> image::order
{
  constexpr std::array values{ image::order::gray, image::order::gray_alpha, image::order::rgb, image::order::rgba };
  return values.at(channels - 1);
}

constexpr auto compressed(compression method) noexcept -> bool
{ return method == compression::deflate || method == compression::old_deflate; }

struct wire
{
  byte_order order_{};
  bool wide_{};

  [[nodiscard]] constexpr auto offset_size() const noexcept -> unsigned { return wide_ ? 8U : 4U; }

  [[nodiscard]] constexpr auto count_size() const noexcept -> unsigned { return wide_ ? 8U : 2U; }

  [[nodiscard]] constexpr auto header_size() const noexcept -> unsigned { return offset_size() * 2; }

  [[nodiscard]] constexpr auto tag_size() const noexcept -> unsigned { return 4 + (offset_size() * 2); }

  [[nodiscard]] constexpr auto alignment() const noexcept -> unsigned { return wide_ ? 8U : 2U; }

  template<class T> [[nodiscard]] constexpr auto read(bytes data) const noexcept -> T
  {
    auto const part = data.first<sizeof(T)>();
    return order_ == byte_order::little ? support::read_le<T>(part) : support::read_be<T>(part);
  }

  [[nodiscard]] constexpr auto number(bytes data, unsigned size) const noexcept -> std::uint64_t
  {
    if (size == 2) { return read<std::uint16_t>(data); }
    if (size == 4) { return read<std::uint32_t>(data); }
    return read<std::uint64_t>(data);
  }

  template<class T> constexpr void put(storage data, T value) const noexcept
  {
    auto const encoded = order_ == byte_order::little ? support::write_le(value) : support::write_be(value);
    std::ranges::copy(encoded, data.begin());
  }
};

struct table
{
  std::uint64_t offset_{};
  std::uint64_t count_{};
  unsigned width_{};

  [[nodiscard]] auto address(std::uint64_t index) const noexcept -> std::uint64_t { return offset_ + (index * width_); }
};

struct block
{
  std::uint32_t left_{};
  std::uint32_t top_{};
  unsigned plane_{};
  unsigned slot_{};
  unsigned rows_{};
  std::size_t size_{};
};

struct geometry
{
  image::geometry image_{};
  unsigned channels_{};
  unsigned planes_{};
  unsigned components_{};
  unsigned width_{};
  unsigned rows_{};
  unsigned across_{};
  unsigned down_{};
  unsigned count_{};
  std::size_t block_stride_{};
  std::size_t block_size_{};
  std::size_t workspace_{};
  std::uint64_t expanded_{};
  bool tiled_{};

  // Physical arrays are plane-major. Decode in band order to avoid a whole-page canvas.
  [[nodiscard]] auto at(unsigned logical, format const &spec) const noexcept -> block
  {
    auto const plane = logical % planes_;
    auto const tile = logical / planes_;
    auto const top = (tile / across_) * rows_;
    auto const height = tiled_ ? rows_ : std::min(rows_, spec.layout_.height_ - top);
    return { .left_ = (tile % across_) * width_,
      .top_ = top,
      .plane_ = plane,
      .slot_ = (plane * across_ * down_) + tile,
      .rows_ = height,
      .size_ = height * block_stride_ };
  }
};

inline auto validate_profile(format const &spec) noexcept -> status
{
  auto const &layout = spec.layout_;
  if (layout.order_ == image::order::indexed || spec.rows_ == 0) {
    return status::fail({ errc::invalid_argument, field::flags });
  }
  auto const method = spec.compression_;
  if (!compressed(method) && method != compression::raw && method != compression::lzw
      && method != compression::packbits) {
    return status::fail({ errc::unsupported_coder, field::method });
  }
  if (spec.predictor_ && (layout.depth_ < octet || (!compressed(method) && method != compression::lzw))) {
    return status::fail({ errc::unsupported_coder, field::flags });
  }
  if (spec.white_zero_ && layout.order_ != image::order::gray && layout.order_ != image::order::gray_alpha) {
    return status::fail({ errc::invalid_argument, field::flags });
  }
  return status::success();
}

inline auto measure(format const &spec, limits const &policy, geometry &out) noexcept -> status
{
  auto const &layout = spec.layout_;
  auto const measured = image::measure(layout, policy.image_);
  if (auto const *bad = measured.error_if()) { return status::fail(*bad); }
  auto const profile = validate_profile(spec);
  if (!profile.has_value()) { return profile; }
  out.image_ = *measured.value_if();
  out.channels_ = image::channels(layout.order_);
  out.planes_ = spec.planar_ ? out.channels_ : 1;
  out.components_ = out.channels_ / out.planes_;
  out.tiled_ = spec.tile_width_ != 0;
  if (out.tiled_ && (spec.tile_width_ % tile_unit != 0 || spec.rows_ % tile_unit != 0)) {
    return status::fail({ errc::invalid_argument, field::block_count });
  }
  auto const visible = std::min(spec.rows_, layout.height_);
  out.width_ = out.tiled_ ? spec.tile_width_ : layout.width_;
  out.rows_ = out.tiled_ ? spec.rows_ : visible;
  out.across_ = 1 + ((layout.width_ - 1) / out.width_);
  out.down_ = 1 + ((layout.height_ - 1) / out.rows_);
  if (out.across_ > policy.max_blocks_ / out.planes_ / out.down_) {
    return status::fail({ errc::capacity_exceeded, field::block_count });
  }
  out.count_ = out.across_ * out.down_ * out.planes_;
  auto const block_layout = image::layout{
    .width_ = out.width_, .height_ = out.rows_, .order_ = sample_order(out.components_), .depth_ = layout.depth_
  };
  auto const extent =
    image::measure(block_layout, { .max_width_ = max_long, .max_height_ = max_long, .max_pixels_ = maximum });
  if (auto const *bad = extent.error_if()) { return status::fail(*bad); }
  out.block_stride_ = extent.value_if()->row_bytes_;
  out.block_size_ = extent.value_if()->extent_;
  auto const band = out.image_.row_bytes_ * visible;
  if (out.block_size_ > std::numeric_limits<std::size_t>::max() - band) {
    return status::fail({ errc::numeric_overflow, field::workspace });
  }
  out.workspace_ = out.block_size_ + band;
  if (out.workspace_ > policy.max_workspace_bytes_) {
    return status::fail({ errc::capacity_exceeded, field::workspace });
  }
  auto const packed = out.image_.row_bytes_ * layout.height_;
  if (out.tiled_ && out.block_size_ > maximum / out.count_) {
    return status::fail({ errc::numeric_overflow, field::plain_size });
  }
  out.expanded_ = out.tiled_ ? static_cast<std::uint64_t>(out.block_size_) * out.count_ : packed;
  if (out.expanded_ > policy.max_expanded_bytes_) {
    return status::fail({ errc::capacity_exceeded, field::plain_size });
  }
  if (packed > policy.max_output_bytes_) { return status::fail({ errc::output_limit_exceeded, field::output }); }
  return status::success();
}

class directory;
class reader;

struct record
{
  wire wire_{};
  std::uint64_t extent_{};
  std::uint64_t metadata_{};
  std::uint64_t tags_{};
  unsigned index_{};
  format spec_{};
  geometry shape_{};
  table offsets_{};
  table sizes_{};
};

// NOLINTEND(cppcoreguidelines-avoid-magic-numbers,readability-magic-numbers)
}// namespace dacoexec::detail::tiff

namespace dacoexec::tiff {
class page
{
  detail::tiff::record data_{};
  friend class detail::tiff::directory;
  friend class detail::tiff::reader;

public:
  [[nodiscard]] auto index() const noexcept -> unsigned { return data_.index_; }

  [[nodiscard]] auto order() const noexcept -> byte_order { return data_.wire_.order_; }

  [[nodiscard]] auto bigtiff() const noexcept -> bool { return data_.wire_.wide_; }

  [[nodiscard]] auto info() const noexcept -> format const & { return data_.spec_; }

  [[nodiscard]] auto blocks() const noexcept -> unsigned { return data_.shape_.count_; }

  [[nodiscard]] auto workspace_size() const noexcept -> std::size_t { return data_.shape_.workspace_; }

  [[nodiscard]] auto pixel_bytes() const noexcept -> std::size_t { return data_.shape_.image_.extent_; }
};
}// namespace dacoexec::tiff
#endif
