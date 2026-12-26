//! Bounded TIFF directory traversal and checked strip or tile ranges.
#ifndef DACOEXEC_DETAIL_TIFF_INDEX_HPP
#define DACOEXEC_DETAIL_TIFF_INDEX_HPP
#include <dacoexec/detail/tiff/wire.hpp>// IWYU pragma: export

namespace dacoexec::detail::tiff {
// NOLINTBEGIN(cppcoreguidelines-avoid-magic-numbers,readability-magic-numbers) TIFF 6.0 and BigTIFF tag widths and
// offsets.
using index_result = result<index_status>;

constexpr auto pending() noexcept -> index_result { return index_result::success(index_status::yielded); }

struct block_range
{
  support::range_request read_{};
  std::array<std::byte, 8> buffer_{};
  std::uint64_t offset_{};
  std::uint64_t size_{};
  bool length_{};

  void begin(record const &data, block const &current) noexcept
  {
    read_ = { .offset_ = data.offsets_.address(current.slot_), .size_ = data.offsets_.width_ };
    length_ = false;
  }

  auto advance(archive::range_source auto &source, record const &data, block const &current) noexcept -> result<bool>
  {
    auto const ready = read_.advance(source, data.extent_, buffer_);
    if (!ready.has_value() || !*ready.value_if()) { return ready; }
    if (!length_) {
      offset_ = data.wire_.number(buffer_, data.offsets_.width_);
      if (offset_ < data.wire_.header_size() || offset_ >= data.extent_) {
        return result<bool>::fail(at_byte(errc::invalid_archive, field::input, read_.offset_));
      }
      read_ = { .offset_ = data.sizes_.address(current.slot_), .size_ = data.sizes_.width_ };
      length_ = true;
      return result<bool>::success(false);
    }
    size_ = data.wire_.number(buffer_, data.sizes_.width_);
    if (size_ == 0 || !contains_range(data.extent_, offset_, size_)
        || (data.spec_.compression_ == compression::raw && size_ != current.size_)) {
      return result<bool>::fail(at_byte(errc::invalid_archive, field::payload_size, read_.offset_));
    }
    return result<bool>::success(true);
  }
};

struct tags
{
  unsigned channels_ = 1;
  unsigned photo_ = max_long;
  unsigned depth_ = 1;
  unsigned depth_count_ = 1;
  unsigned samples_{};
  std::uint64_t photo_at_{};
  std::uint64_t channels_at_{};
  std::uint64_t method_at_{};
  std::uint64_t depth_at_{};
  unsigned alpha_{};
  std::uint32_t strip_rows_{};
  std::uint32_t tile_rows_{};
  bool tiles_{};
  bool tile_sizes_{};
};

class directory
{
  enum class stage : std::uint8_t { idle, header, wide, count, entry, values, link, ranges, next };
  stage next_ = stage::idle;
  limits policy_{};
  record data_{};
  tags tags_{};
  dacoexec::tiff::page current_{};
  std::array<std::uint64_t, page_capacity> visited_{};
  std::array<std::byte, 20> buffer_{};
  support::range_request read_{};
  std::uint64_t cursor_{};
  std::uint64_t link_{};
  unsigned pages_{};
  unsigned entries_{};
  unsigned last_{};
  unsigned values_{};
  unsigned logical_{};
  block_range range_{};
  std::uint64_t packed_{};

  [[nodiscard]] static auto bad(field item, std::uint64_t position, errc code = errc::invalid_archive) noexcept
    -> index_result
  { return index_result::fail(at_byte(code, item, position)); }

  [[nodiscard]] auto value_position() const noexcept -> std::uint64_t
  { return read_.offset_ + 4 + data_.wire_.offset_size(); }

  auto charge(std::uint64_t size) noexcept -> bool
  {
    if (size > policy_.max_metadata_bytes_ - data_.metadata_) { return false; }
    data_.metadata_ += size;
    return true;
  }

  auto begin(std::uint64_t position) noexcept -> index_result
  {
    if (link_ == 0) {
      return pages_ == 0 ? bad(field::frame_count, position) : index_result::success(index_status::done);
    }
    if (link_ < data_.wire_.header_size() || link_ % 2 != 0 || link_ >= data_.extent_) {
      return bad(field::input, position);
    }
    // libtiff writes even offsets for both classic and 64-bit directories.
    auto const seen = std::span(visited_).first(pages_);
    if (std::ranges::find(seen, link_) != seen.end()) { return bad(field::frame_count, position); }
    if (pages_ == policy_.max_pages_) { return bad(field::frame_count, position, errc::capacity_exceeded); }
    visited_.at(pages_) = link_;
    data_.index_ = pages_;
    data_.offsets_ = data_.sizes_ = {};
    data_.spec_ = {};
    tags_ = {};
    last_ = 0;
    read_ = { .offset_ = link_, .size_ = data_.wire_.count_size() };
    next_ = stage::count;
    return pending();
  }

  auto header() noexcept -> index_result
  {
    auto &encoding = data_.wire_;
    if (next_ == stage::header) {
      if (buffer_.front() != buffer_.at(1)
          || (buffer_.front() != std::byte{ 'I' } && buffer_.front() != std::byte{ 'M' })) {
        return bad(field::signature, 0);
      }
      encoding.order_ = buffer_.front() == std::byte{ 'I' } ? byte_order::little : byte_order::big;
      auto const version = encoding.read<std::uint16_t>(bytes(buffer_).subspan(2));
      if (version != classic && version != bigtiff) {
        return index_result::fail(at_byte(errc::invalid_archive, field::signature, 2));
      }
      encoding.wide_ = version == bigtiff;
      if (encoding.wide_) {
        if (encoding.read<std::uint16_t>(bytes(buffer_).subspan(4)) != 8) {
          return index_result::fail(at_byte(errc::unsupported_coder, field::flags, 4));
        }
        if (encoding.read<std::uint16_t>(bytes(buffer_).subspan(6)) != 0) {
          return index_result::fail(at_byte(errc::invalid_archive, field::reserved, 6));
        }
        next_ = stage::wide;
        read_ = { .offset_ = 8, .size_ = 8 };
        return pending();
      }
    }
    if (!charge(encoding.header_size())) { return bad(field::extra, 0, errc::capacity_exceeded); }
    link_ = encoding.number(bytes(buffer_).subspan(encoding.wide_ ? 0 : 4), encoding.offset_size());
    return begin(encoding.offset_size());
  }

  auto next_entry() noexcept -> index_result
  {
    next_ = entries_ == 0 ? stage::link : stage::entry;
    read_ = { .offset_ = cursor_, .size_ = entries_ == 0 ? data_.wire_.offset_size() : data_.wire_.tag_size() };
    cursor_ += read_.size_;
    return pending();
  }

  auto entry_count() noexcept -> index_result
  {
    auto const &encoding = data_.wire_;
    auto const number = encoding.number(buffer_, encoding.count_size());
    if (number == 0) { return bad(field::table_count, read_.offset_); }
    if (number > policy_.max_tags_ - data_.tags_) {
      return bad(field::table_count, read_.offset_, errc::capacity_exceeded);
    }
    data_.tags_ += number;
    auto const length = encoding.count_size() + (encoding.tag_size() * number) + encoding.offset_size();
    if (!contains_range(data_.extent_, read_.offset_, length)) {
      return bad(field::input, data_.extent_, errc::truncated_archive);
    }
    if (!charge(length)) { return bad(field::extra, read_.offset_, errc::capacity_exceeded); }
    entries_ = static_cast<unsigned>(number);
    cursor_ = read_.offset_ + read_.size_;
    return next_entry();
  }

  auto uniform(bytes data, std::uint64_t position) noexcept -> index_result
  {
    auto const value = data_.wire_.read<std::uint16_t>(data);
    for (unsigned i = 1; i < values_; ++i) {
      if (data_.wire_.read<std::uint16_t>(data.subspan(std::size_t{ i } * 2)) != value) {
        return bad(field::flags, position + (std::uint64_t{ i } * 2), errc::unsupported_coder);
      }
    }
    if (last_ == static_cast<unsigned>(tag::bits)) {
      tags_.depth_ = value;
      tags_.depth_at_ = position;
      tags_.depth_count_ = values_;
    } else {
      if (value != 1) { return bad(field::flags, position, errc::unsupported_coder); }
      tags_.samples_ = values_;
    }
    return next_entry();
  }

  auto scalar(tag key, type kind, std::uint64_t count, bytes value) noexcept -> index_result
  {
    if (count != 1) { return bad(field::table_count, read_.offset_ + 4); }
    bool const dimension =
      key == tag::width || key == tag::height || key == tag::rows || key == tag::tile_width || key == tag::tile_height;
    if (kind != type::short_value && (!dimension || kind != type::long_value)) {
      return bad(field::flags, read_.offset_ + 2);
    }
    auto const number = static_cast<std::uint32_t>(data_.wire_.number(value, kind == type::short_value ? 2 : 4));
    if (dimension && number == 0) { return bad(field::plain_size, value_position()); }
    auto &spec = data_.spec_;
    switch (key) {
    case tag::width:
      spec.layout_.width_ = number;
      break;
    case tag::height:
      spec.layout_.height_ = number;
      break;
    case tag::rows:
      tags_.strip_rows_ = number;
      break;
    case tag::tile_width:
      spec.tile_width_ = number;
      break;
    case tag::tile_height:
      tags_.tile_rows_ = number;
      break;
    case tag::method:
      spec.compression_ = static_cast<compression>(number);
      tags_.method_at_ = value_position();
      break;
    case tag::photometric:
      tags_.photo_ = number;
      tags_.photo_at_ = value_position();
      break;
    case tag::channels:
      tags_.channels_ = number;
      tags_.channels_at_ = value_position();
      break;
    case tag::extra:
      if (number != 2) { return bad(field::flags, value_position(), errc::unsupported_coder); }
      tags_.alpha_ = number;
      break;
    case tag::orientation:
    case tag::fill_order:
      if (number != 1) { return bad(field::flags, value_position(), errc::unsupported_coder); }
      break;
    case tag::planar:
    case tag::predictor:
      if (number != 1 && number != 2) { return bad(field::flags, value_position(), errc::unsupported_coder); }
      if (key == tag::planar) {
        spec.planar_ = number == 2;
      } else {
        spec.predictor_ = number == 2;
      }
      break;
    default:
      break;
    }
    return next_entry();
  }

  auto locations(tag key, type kind, table const &values) noexcept -> index_result
  {
    if (kind != type::short_value && kind != type::long_value && kind != type::long8) {
      return bad(field::flags, read_.offset_ + 2);
    }
    auto const offsets = key == tag::tiles || key == tag::strips;
    auto &dest = offsets ? data_.offsets_ : data_.sizes_;
    if (dest.count_ != 0) { return bad(field::block_type, read_.offset_); }
    dest = values;
    if (offsets) {
      tags_.tiles_ = key == tag::tiles;
    } else {
      tags_.tile_sizes_ = key == tag::tile_sizes;
    }
    return next_entry();
  }

  auto entry() noexcept -> index_result
  {
    --entries_;
    auto const &encoding = data_.wire_;
    auto const number = encoding.read<std::uint16_t>(buffer_);
    if (number <= last_) { return bad(field::packet, read_.offset_); }
    last_ = number;
    auto const key = static_cast<tag>(number);
    auto const code = encoding.read<std::uint16_t>(bytes(buffer_).subspan(2));
    constexpr std::array<unsigned, 19> widths{ 0, 1, 1, 2, 4, 8, 1, 1, 2, 4, 8, 4, 8, 4, 0, 0, 8, 8, 8 };
    if (code >= widths.size() || widths.at(code) == 0 || (code >= 16 && !encoding.wide_)) {
      return bad(field::flags, read_.offset_ + 2, errc::unsupported_coder);
    }
    auto const kind = static_cast<type>(code);
    auto const width = widths.at(code);
    auto const count = encoding.number(bytes(buffer_).subspan(4), encoding.offset_size());
    if (count == 0 || count > maximum / width) { return bad(field::table_count, read_.offset_ + 4); }
    auto const size = count * width;
    auto const inline_offset = 4 + encoding.offset_size();
    auto const value = bytes(buffer_).subspan(inline_offset);
    auto const external = size > encoding.offset_size();
    auto const offset = external ? encoding.number(value, encoding.offset_size()) : read_.offset_ + inline_offset;
    if (external) {
      if (offset < encoding.header_size() || offset % 2 != 0 || !contains_range(data_.extent_, offset, size)) {
        return bad(field::extra, value_position());
      }
      if (!charge(size)) { return bad(field::extra, read_.offset_ + 4, errc::capacity_exceeded); }
    }
    switch (key) {
    case tag::bits:
    case tag::sample_format:
      if (kind != type::short_value) { return bad(field::flags, read_.offset_ + 2, errc::unsupported_coder); }
      if (count > 4) { return bad(field::flags, read_.offset_ + 4, errc::unsupported_coder); }
      values_ = static_cast<unsigned>(count);
      if (!external) { return uniform(value, offset); }
      read_ = { .offset_ = offset, .size_ = static_cast<std::size_t>(size) };
      next_ = stage::values;
      return pending();
    case tag::tiles:
    case tag::strips:
    case tag::tile_sizes:
    case tag::strip_sizes:
      return locations(key, kind, { .offset_ = offset, .count_ = count, .width_ = width });
    case tag::width:
    case tag::height:
    case tag::rows:
    case tag::tile_width:
    case tag::tile_height:
    case tag::method:
    case tag::photometric:
    case tag::channels:
    case tag::extra:
    case tag::orientation:
    case tag::fill_order:
    case tag::planar:
    case tag::predictor:
      return scalar(key, kind, count, value);
    default:
      return next_entry();
    }
  }

  [[nodiscard]] auto check_samples() const noexcept -> index_result
  {
    auto const &layout = data_.spec_.layout_;
    if (tags_.photo_ == max_long || layout.width_ == 0 || layout.height_ == 0) {
      // An absent tag has no wire position.
      return index_result::fail({ errc::invalid_archive, field::plain_size });
    }
    if (tags_.channels_ == 0) { return bad(field::plain_size, tags_.channels_at_); }
    if (tags_.photo_ > 2) { return bad(field::flags, tags_.photo_at_, errc::unsupported_coder); }
    if (tags_.channels_ > 4) { return bad(field::flags, tags_.channels_at_, errc::unsupported_coder); }
    if (tags_.depth_ > 16) { return bad(field::flags, tags_.depth_at_, errc::unsupported_coder); }
    return pending();
  }

  auto finish() noexcept -> index_result
  {
    link_ = data_.wire_.number(buffer_, data_.wire_.offset_size());
    auto &spec = data_.spec_;
    auto const checked = check_samples();
    if (!checked.has_value()) { return checked; }
    auto const count = (tags_.photo_ == 2 ? 3U : 1U) + static_cast<unsigned>(tags_.alpha_ == 2);
    if (tags_.channels_ != count || tags_.depth_count_ != count || (tags_.samples_ != 0 && tags_.samples_ != count)) {
      return index_result::fail({ errc::invalid_archive, field::flags });
    }
    spec.layout_.depth_ = static_cast<std::uint8_t>(tags_.depth_);
    spec.layout_.order_ = sample_order(count);
    spec.white_zero_ = tags_.photo_ == 0;
    auto const tiled = spec.tile_width_ != 0;
    if (tags_.tiles_ != tiled || tags_.tile_sizes_ != tiled || (tags_.tile_rows_ != 0) != tiled
        || (tiled && tags_.strip_rows_ != 0)) {
      return index_result::fail({ errc::invalid_archive, field::block_type });
    }
    spec.rows_ = tiled ? tags_.tile_rows_ : tags_.strip_rows_;
    if (!tiled && tags_.strip_rows_ == 0) { spec.rows_ = max_long; }
    auto const measured = measure(spec, policy_, data_.shape_);
    if (auto const *bad_value = measured.error_if()) {
      auto error = *bad_value;
      if (error.field_ == field::method) { return bad(field::method, tags_.method_at_, error.code_); }
      if (error.code_ == errc::invalid_argument && error.field_ == field::plain_size && tags_.depth_at_ != 0) {
        return bad(field::plain_size, tags_.depth_at_);
      }
      if (error.code_ == errc::invalid_argument) { error.code_ = errc::invalid_archive; }
      return index_result::fail(error);
    }
    if (data_.shape_.count_ != data_.offsets_.count_ || data_.shape_.count_ != data_.sizes_.count_) {
      return index_result::fail({ errc::invalid_archive, field::block_count });
    }
    logical_ = 0;
    packed_ = 0;
    range_.begin(data_, data_.shape_.at(0, spec));
    next_ = stage::ranges;
    return pending();
  }

  auto ranges(archive::range_source auto &source) noexcept -> index_result
  {
    auto const ready = range_.advance(source, data_, data_.shape_.at(logical_, data_.spec_));
    if (auto const *error = ready.error_if()) { return index_result::fail(*error); }
    if (!*ready.value_if()) { return pending(); }
    if (range_.size_ > policy_.max_input_bytes_ - packed_) {
      return bad(field::input, range_.read_.offset_, errc::input_limit_exceeded);
    }
    packed_ += range_.size_;
    if (++logical_ != data_.shape_.count_) {
      range_.begin(data_, data_.shape_.at(logical_, data_.spec_));
      return pending();
    }
    ++pages_;
    current_.data_ = data_;
    next_ = stage::next;
    return index_result::success(index_status::page);
  }

  auto advance(archive::range_source auto &source) noexcept -> index_result
  {
    if (next_ == stage::next) { return begin(read_.offset_); }
    if (next_ == stage::ranges) { return ranges(source); }
    if (!contains_range(data_.extent_, read_.offset_, read_.size_)) {
      return bad(field::input, data_.extent_, errc::truncated_archive);
    }
    auto const ready = read_.advance(source, data_.extent_, buffer_);
    if (auto const *error = ready.error_if()) { return index_result::fail(*error); }
    if (!*ready.value_if()) { return pending(); }
    switch (next_) {
    case stage::header:
    case stage::wide:
      return header();
    case stage::count:
      return entry_count();
    case stage::entry:
      return entry();
    case stage::values:
      return uniform(buffer_, read_.offset_);
    default:
      return finish();
    }
  }

public:
  auto reset(std::uint64_t extent, limits policy = {}) noexcept -> status
  {
    next_ = stage::idle;
    current_ = {};
    pages_ = 0;
    if (extent > policy.max_input_bytes_) { return status::fail({ errc::input_limit_exceeded, field::input }); }
    if (policy.max_pages_ > page_capacity) { return status::fail({ errc::invalid_argument, field::limits }); }
    policy_ = policy;
    data_ = { .extent_ = extent };
    read_ = { .size_ = 8 };
    next_ = stage::header;
    return status::success();
  }

  auto step(archive::range_source auto &source, work_quota work) noexcept -> index_result
  {
    if (next_ == stage::idle) { return index_result::fail({ errc::invalid_state, field::session }); }
    if (work == 0) {
      next_ = stage::idle;
      return index_result::fail({ errc::invalid_argument, field::work });
    }
    while (work-- != 0) {
      auto const advanced = advance(source);
      if (!advanced.has_value() || *advanced.value_if() == index_status::done) {
        next_ = stage::idle;
        return advanced;
      }
      if (*advanced.value_if() == index_status::page) { return advanced; }
    }
    return pending();
  }

  auto cancel() noexcept -> index_result
  {
    if (next_ == stage::idle) { return index_result::fail({ errc::invalid_state, field::session }); }
    next_ = stage::idle;
    return index_result::success(index_status::cancelled);
  }

  [[nodiscard]] auto current() const noexcept -> dacoexec::tiff::page const & { return current_; }

  [[nodiscard]] auto progress() const noexcept -> unsigned { return pages_; }
};

// NOLINTEND(cppcoreguidelines-avoid-magic-numbers,readability-magic-numbers)
}// namespace dacoexec::detail::tiff

namespace dacoexec::tiff {
using index = detail::tiff::directory;
}
#endif
