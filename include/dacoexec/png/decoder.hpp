//! Strict static PNG decoding with caller-owned row and optional Adam7 storage.
#ifndef DACOEXEC_PNG_DECODER_HPP
#define DACOEXEC_PNG_DECODER_HPP
#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <dacoexec/decoder.hpp>
#include <dacoexec/detail/codec/step.hpp>
#include <dacoexec/detail/png/wire.hpp>// IWYU pragma: export
#include <dacoexec/detail/support/crc32.hpp>
#include <dacoexec/image.hpp>// IWYU pragma: export
#include <dacoexec/zlib/decoder.hpp>
#include <optional>
#include <span>

namespace dacoexec::detail::png {
constexpr auto u32(bytes data, std::size_t offset = 0) noexcept -> std::uint32_t
{ return support::read_be<std::uint32_t>(data.subspan(offset).first<4>()); }

inline auto parse_header(bytes data, dacoexec::png::limits const &policy) noexcept -> result<header>
{
  using outcome = result<header>;
  using image::order;
  image::layout layout{ .width_ = u32(data),
    .height_ = u32(data, 4),
    .depth_ = std::to_integer<std::uint8_t>(data.subspan(depth_position).front()) };
  switch (std::to_integer<unsigned>(data.subspan(color_position).front())) {
  case gray:
    layout.order_ = order::gray;
    break;
  case rgb:
    layout.order_ = order::rgb;
    break;
  case indexed:
    layout.order_ = order::indexed;
    break;
  case gray_alpha:
    layout.order_ = order::gray_alpha;
    break;
  case rgba:
    layout.order_ = order::rgba;
    break;
  default:
    return outcome::fail({ errc::invalid_archive, field::method });
  }
  if (data.subspan(compression_position).front() != std::byte{} || data.subspan(filter_position).front() != std::byte{}
      || data.subspan(interlace_position).front() > std::byte{ 1 }) {
    return outcome::fail({ errc::invalid_archive, field::method });
  }
  auto const info = describe(layout, data.subspan(interlace_position).front() == std::byte{ 1 }, policy);
  if (auto const *error = info.error_if()) {
    if (error->code_ == errc::invalid_argument) { return outcome::fail({ errc::invalid_archive, field::plain_size }); }
    return info;
  }
  auto const &value = *info.value_if();
  if (value.pixel_bytes_ > policy.max_output_bytes_) {
    return outcome::fail({ errc::output_limit_exceeded, field::output });
  }
  if (value.workspace_bytes_ > policy.max_workspace_bytes_) {
    return outcome::fail({ errc::capacity_exceeded, field::workspace });
  }
  return info;
}

inline auto valid_type(bytes tag) noexcept -> bool
{
  auto const letter = [](std::byte value) -> bool {
    return (value >= std::byte{ 'a' } && value <= std::byte{ 'z' })
           || (value >= std::byte{ 'A' } && value <= std::byte{ 'Z' });
  };
  return std::ranges::all_of(tag, letter) && tag.subspan(2).front() <= std::byte{ 'Z' };
}
}// namespace dacoexec::detail::png

namespace dacoexec::png {
inline constexpr auto header_bytes = detail::png::prefix_size;

//! Check the signature and IHDR to size caller scratch. Replay the prefix to step.
inline auto inspect(std::span<std::byte const> prefix, limits const &policy = {}) noexcept -> result<header>
{
  namespace wire = detail::png;
  using outcome = result<header>;
  if (header_bytes > policy.max_input_bytes_) { return outcome::fail({ errc::input_limit_exceeded, field::input }); }
  if (prefix.size() < header_bytes) {
    return outcome::fail({ errc::truncated_input, field::signature, prefix.size() * wire::octet });
  }
  if (!std::ranges::equal(prefix.first(wire::signature.size()), wire::signature)) {
    return outcome::fail({ errc::invalid_archive, field::signature, 0 });
  }
  auto const chunk = prefix.subspan(wire::signature.size());
  if (wire::u32(chunk) != wire::header_data) {
    return outcome::fail({ errc::invalid_archive, field::payload_size, wire::signature.size() * wire::octet });
  }
  if (wire::u32(chunk, 4) != wire::ihdr) {
    return outcome::fail({ errc::invalid_archive,
      field::frame_tag,
      (wire::signature.size() + wire::chunk_header - wire::type_size) * wire::octet });
  }
  constexpr auto offset = wire::chunk_header + wire::header_data;
  if (detail::support::crc32(chunk.subspan(4, 4 + wire::header_data)) != wire::u32(chunk, offset)) {
    return outcome::fail({ errc::checksum_mismatch, field::checksum, (wire::signature.size() + offset) * wire::octet });
  }
  return wire::parse_header(chunk.subspan(wire::chunk_header, wire::header_data), policy);
}
}// namespace dacoexec::png

namespace dacoexec::detail::png {
class reader
{
  using outcome = codec::step_result;
  enum class stage : std::uint8_t {
    magic,
    chunk,
    data,
    checksum,
    clear,
    finish_stream,
    unfilter,
    pixels,
    deliver,
    canvas,
    eof
  };
  stage next_ = stage::magic;
  codec::session state_{};
  dacoexec::png::limits limits_{};
  dacoexec::zlib::decoder child_;
  std::optional<failure> child_error_;
  header info_{};
  rows scan_{};
  page scratch_;
  std::array<std::byte, chunk_header> fixed_{};
  std::array<std::byte, palette_capacity * 3> metadata_{};
  std::array<image::rgba8, palette_capacity> palette_{};
  std::optional<dacoexec::png::transparent_sample> key_;
  std::size_t colors_{};
  std::uint64_t skipped_{};
  std::size_t filled_{};
  std::uint32_t tag_{};
  std::uint32_t length_{};
  std::uint32_t remaining_{};
  std::uint32_t crc_{};
  bool have_header_{};
  bool have_idat_{};
  bool closed_{};
  bool transparency_{};
  bool alternate_{};
  bool have_filter_{};
  std::size_t inflated_{};
  std::size_t cursor_{};

  static auto more() noexcept -> outcome { return outcome::success(step_status::yielded); }

  // Used immediately after the complete fixed field has been consumed.
  [[nodiscard]] auto field_error(errc code, field what, std::uint64_t bytes_back) const noexcept -> outcome
  { return outcome::fail({ code, what, state_.progress_.bit_offset_ - (bytes_back * octet) }); }

  [[nodiscard]] auto current() const noexcept -> page
  { return scratch_.subspan(1 + (alternate_ ? info_.row_bytes_ : 0), scan_.size_); }

  [[nodiscard]] auto previous() const noexcept -> bytes
  {
    if (scan_.row_ == 0) { return {}; }
    return scratch_.subspan(1 + (alternate_ ? 0 : info_.row_bytes_), scan_.size_);
  }

  [[nodiscard]] auto canvas() const noexcept -> page
  { return scratch_.subspan(1 + (info_.row_bytes_ * 2), info_.pixel_bytes_); }

  auto start_chunk() noexcept -> outcome
  {
    tag_ = u32(fixed_, 4);
    length_ = u32(fixed_);
    remaining_ = length_;
    auto const type = bytes(fixed_).last(4);
    crc_ = support::crc32(type);
    if (length_ > maximum) { return field_error(errc::invalid_archive, field::payload_size, chunk_header); }
    if (!valid_type(type) || (tag_ == ihdr) == have_header_) {
      return field_error(errc::invalid_archive, field::frame_tag, type_size);
    }
    if (state_.progress_.blocks_ >= limits_.max_chunks_) {
      return field_error(errc::capacity_exceeded, field::block_count, chunk_header);
    }
    if (tag_ == idat) {
      if (closed_ || (info_.layout_.order_ == image::order::indexed && (colors_ == 0U))) {
        return field_error(errc::invalid_archive, field::frame_tag, type_size);
      }
      have_idat_ = true;
    } else {
      auto const valid = check_metadata(type.front());
      if (!valid.has_value()) { return valid; }
    }
    next_ = have_idat_ && !closed_ && tag_ != idat ? stage::finish_stream : stage::data;
    return more();
  }

  [[nodiscard]] auto check_transparency() const noexcept -> outcome
  {
    auto const order = info_.layout_.order_;
    auto const legal = (order == image::order::indexed && length_ > 0 && length_ <= colors_)
                       || (order == image::order::rgb && length_ == rgb_key_size)
                       || (order == image::order::gray && length_ == 2);
    if (transparency_ || have_idat_ || order == image::order::gray_alpha || order == image::order::rgba
        || (order == image::order::indexed && colors_ == 0)) {
      return field_error(errc::invalid_archive, field::extra, type_size);
    }
    if (!legal) { return field_error(errc::invalid_archive, field::extra, chunk_header); }
    return more();
  }

  auto check_metadata(std::byte first) noexcept -> outcome
  {
    if (tag_ == ihdr) {
      return length_ == header_data ? more() : field_error(errc::invalid_archive, field::payload_size, chunk_header);
    }
    if (tag_ == iend) {
      if (length_ != 0) { return field_error(errc::invalid_archive, field::payload_size, chunk_header); }
      return have_idat_ ? more() : field_error(errc::invalid_archive, field::frame_tag, type_size);
    }
    if (length_ > limits_.max_metadata_bytes_ - skipped_) {
      return field_error(errc::capacity_exceeded, field::extra, chunk_header);
    }
    skipped_ += length_;
    auto const order = info_.layout_.order_;
    if (tag_ == plte) {
      if ((colors_ != 0U) || transparency_ || have_idat_ || order == image::order::gray
          || order == image::order::gray_alpha) {
        return field_error(errc::invalid_archive, field::extra, type_size);
      }
      if ((length_ == 0U) || length_ > metadata_.size() || ((length_ % 3) != 0U)
          || (order == image::order::indexed && length_ / 3 > (1U << info_.layout_.depth_))) {
        return field_error(errc::invalid_archive, field::extra, chunk_header);
      }
    } else if (tag_ == trns) {
      return check_transparency();
    } else if (first <= std::byte{ 'Z' } || tag_ == actl || tag_ == fctl || tag_ == fdat) {
      return field_error(errc::unsupported_coder, field::frame_tag, type_size);
    }
    return more();
  }

  auto begin_image() noexcept -> outcome
  {
    auto const parsed = parse_header(bytes(metadata_).first(header_data), limits_);
    if (auto const *error = parsed.error_if()) { return outcome::fail(*error); }
    info_ = *parsed.value_if();
    if (scratch_.size() < info_.workspace_bytes_) {
      return outcome::fail({ errc::capacity_exceeded, field::workspace });
    }
    scan_.reset(info_);
    auto const reset = child_.reset({ .max_output_bytes_ = info_.filtered_bytes_ });
    if (auto const *error = reset.error_if()) { return outcome::fail(*error); }
    state_.progress_.reserved_bytes_ = info_.pixel_bytes_;
    have_header_ = true;
    if (info_.interlaced_) { next_ = stage::clear; }
    return more();
  }

  auto transparency() noexcept -> outcome
  {
    transparency_ = true;
    if (info_.layout_.order_ == image::order::indexed) {
      for (std::size_t pos = 0; pos < length_; ++pos) {
        palette_.at(pos).alpha_ = std::to_integer<std::uint8_t>(metadata_.at(pos));
      }
      return more();
    }
    auto const sample = [&](std::size_t offset) -> std::uint16_t {
      return support::read_be<std::uint16_t>(bytes(metadata_).subspan(offset).first<2>());
    };
    dacoexec::png::transparent_sample key{ .red_or_gray_ = sample(0) };
    if (length_ == rgb_key_size) {
      key.green_ = sample(2);
      key.blue_ = sample(4);
    }
    if (std::max({ key.red_or_gray_, key.green_, key.blue_ }) >= (1U << info_.layout_.depth_)) {
      return field_error(errc::invalid_archive, field::extra, checksum_size + length_);
    }
    key_ = key;
    return more();
  }

  auto complete_chunk() noexcept -> outcome
  {
    if (u32(fixed_) != crc_) { return field_error(errc::checksum_mismatch, field::checksum, checksum_size); }
    ++state_.progress_.blocks_;
    next_ = stage::chunk;
    if (tag_ == ihdr) { return begin_image(); }
    if (tag_ == plte) {
      colors_ = length_ / 3;
      for (std::size_t index = 0; index < colors_; ++index) {
        palette_.at(index) = { .red_ = std::to_integer<std::uint8_t>(metadata_.at(3 * index)),
          .green_ = std::to_integer<std::uint8_t>(metadata_.at((3 * index) + 1)),
          .blue_ = std::to_integer<std::uint8_t>(metadata_.at((3 * index) + 2)) };
      }
    }
    if (tag_ == trns) { return transparency(); }
    if (tag_ == iend) { next_ = info_.interlaced_ ? stage::canvas : stage::eof; }
    return more();
  }

  auto framing(codec::step_io &pages) noexcept -> outcome
  {
    if (pages.input_.empty()) { return pages.missing(errc::truncated_input, field::input); }
    auto const length = next_ == stage::checksum ? checksum_size : fixed_.size();
    auto const count = std::min(length - filled_, pages.input_.size());
    std::ranges::copy(pages.input_.first(count), page(fixed_).subspan(filled_).begin());
    auto const taken = pages.consume(count);
    if (auto const *error = taken.error_if()) { return outcome::fail(*error); }
    filled_ += count;
    if (filled_ != length) { return more(); }
    filled_ = 0;
    if (next_ == stage::magic) {
      if (fixed_ != signature) { return field_error(errc::invalid_archive, field::signature, signature.size()); }
      next_ = stage::chunk;
      return more();
    }
    return next_ == stage::checksum ? complete_chunk() : start_chunk();
  }

  auto consume_data(codec::step_io &pages, std::size_t count) noexcept -> outcome
  {
    crc_ = support::extend_crc32(crc_, pages.input_.first(count));
    auto const taken = pages.consume(count);
    if (auto const *error = taken.error_if()) { return outcome::fail(*error); }
    remaining_ -= static_cast<std::uint32_t>(count);
    return more();
  }

  auto inflate(codec::step_io &pages, bool final) noexcept -> outcome
  {
    // IDAT never signals EOF. Close the one zlib stream with an empty
    // final page when the first non-IDAT chunk header has arrived.
    auto const count = final ? 0U : std::min<std::size_t>(remaining_, pages.input_.size());
    page output;
    if (!scan_.done()) { output = have_filter_ ? current().subspan(inflated_) : scratch_.first(1); }
    auto const status = child_.step(pages.input_.first(count), final, output, 1);
    auto const progress = child_.progress();
    auto const accounted = consume_data(pages, progress.consumed_);
    if (!accounted.has_value()) { return accounted; }
    if (have_filter_) {
      inflated_ += progress.written_;
    } else if (progress.written_ != 0U) {
      have_filter_ = true;
    }
    if (auto const *error = status.error_if()) {
      child_error_ = *error;
      if (error->code_ == errc::output_limit_exceeded) {
        return outcome::fail({ errc::invalid_payload, field::plain_size });
      }
      return outcome::fail({ error->code_, error->field_ });
    }
    if (!scan_.done() && inflated_ == scan_.size_) {
      if (scratch_.front() > static_cast<std::byte>(filter::paeth)) {
        return outcome::fail({ errc::invalid_payload, field::method });
      }
      next_ = stage::unfilter;
      return more();
    }
    if (*status.value_if() == step_status::done) {
      if (!scan_.done() || progress.delivered_bytes_ != info_.filtered_bytes_) {
        return outcome::fail({ errc::invalid_payload, field::plain_size });
      }
      closed_ = true;
      next_ = stage::data;
    }
    return more();
  }

  auto data(codec::step_io &pages) noexcept -> outcome
  {
    if (remaining_ == 0U) {
      next_ = stage::checksum;
      return more();
    }
    if (pages.input_.empty()) { return pages.missing(errc::truncated_input, field::body); }
    if (tag_ == idat) { return inflate(pages, false); }
    auto const count = std::min<std::size_t>({ remaining_, pages.input_.size(), codec::step_slice });
    if (tag_ == ihdr || tag_ == plte || tag_ == trns) {
      std::ranges::copy(pages.input_.first(count), page(metadata_).subspan(length_ - remaining_).begin());
    }
    return consume_data(pages, count);
  }

  void ready_row() noexcept
  {
    state_.progress_.decoded_bytes_ += scan_.size_;
    next_ = stage::deliver;
  }

  auto unfilter() noexcept -> outcome
  {
    auto row = current();
    auto const prior = previous();
    auto const mode = static_cast<filter>(scratch_.front());
    auto const stop = cursor_ + std::min(codec::step_slice, row.size() - cursor_);
    for (; cursor_ < stop; ++cursor_) {
      auto const value =
        std::to_integer<int>(row.subspan(cursor_).front()) + predictor(mode, row, cursor_, prior, scan_.distance_);
      row.subspan(cursor_).front() = static_cast<std::byte>(value);
    }
    if (cursor_ == row.size()) {
      cursor_ = 0;
      if (info_.interlaced_ || info_.layout_.order_ == image::order::indexed) {
        next_ = stage::pixels;
      } else {
        ready_row();
      }
    }
    return more();
  }

  auto advance_row() noexcept -> outcome
  {
    scan_.next(info_.layout_);
    if (info_.interlaced_ && scan_.done()) { state_.progress_.decoded_bytes_ = info_.pixel_bytes_; }
    alternate_ = !alternate_;
    cursor_ = inflated_ = 0;
    have_filter_ = false;
    next_ = tag_ == idat ? stage::data : stage::finish_stream;
    return more();
  }

  auto pixels() noexcept -> outcome
  {
    auto const row = current();
    auto const stop = cursor_ + std::min<std::size_t>(codec::step_slice, scan_.width_ - cursor_);
    auto const &pass = passes.at(scan_.pass_);
    for (; cursor_ < stop; ++cursor_) {
      if (info_.layout_.order_ == image::order::indexed && packed(row, cursor_, scan_.bits_) >= colors_) {
        return outcome::fail({ errc::invalid_payload, field::alphabet });
      }
      if (info_.interlaced_) {
        auto line = canvas().subspan(scan_.line() * info_.row_bytes_, info_.row_bytes_);
        move_pixel(row, cursor_, line, pass.start_x_ + (cursor_ * pass.step_x_), scan_.bits_);
      }
    }
    if (cursor_ == scan_.width_) {
      if (info_.interlaced_) { return advance_row(); }
      cursor_ = 0;
      ready_row();
    }
    return more();
  }

  auto transfer(codec::step_io &pages) noexcept -> outcome
  {
    auto const whole = next_ == stage::canvas;
    auto const source = whole ? canvas() : current();
    if (pages.output_.empty()) { return outcome::success(step_status::need_output); }
    auto const drained = pages.drain(source.subspan(cursor_));
    if (auto const *error = drained.error_if()) { return outcome::fail(*error); }
    cursor_ += *drained.value_if();
    if (cursor_ != source.size()) { return more(); }
    if (!whole) { return advance_row(); }
    next_ = stage::eof;
    return more();
  }

  auto advance(codec::step_io &pages) noexcept -> outcome
  {
    switch (next_) {
    case stage::data:
      return data(pages);
    case stage::finish_stream:
      return inflate(pages, true);
    case stage::unfilter:
      return unfilter();
    case stage::pixels:
      return pixels();
    case stage::deliver:
    case stage::canvas:
      return transfer(pages);
    case stage::clear: {
      auto pending = canvas().subspan(cursor_);
      auto const count = std::min(pending.size(), codec::step_slice);
      std::ranges::fill(pending.first(count), std::byte{});
      cursor_ += count;
      if (cursor_ == info_.pixel_bytes_) {
        cursor_ = 0;
        next_ = stage::chunk;
      }
      return more();
    }
    case stage::eof:
      if (!pages.input_.empty()) { return field_error(errc::invalid_archive, field::end_of_stream, 0); }
      if (!state_.final_) { return outcome::success(step_status::need_input); }
      state_.progress_.verified_bytes_ = info_.pixel_bytes_;
      state_.progress_.frames_ = 1;
      return outcome::success(step_status::done);
    default:
      return framing(pages);
    }
  }

public:
  auto reset(dacoexec::png::limits const &policy, page workspace) noexcept -> result<void>
  {
    state_.reset();
    next_ = stage::magic;
    limits_ = policy;
    scratch_ = workspace;
    info_ = {};
    child_error_.reset();
    key_.reset();
    colors_ = filled_ = inflated_ = cursor_ = 0;
    skipped_ = 0;
    have_header_ = have_idat_ = closed_ = transparency_ = alternate_ = have_filter_ = false;
    return result<void>::success();
  }

  auto step(bytes input, bool final, page output, work_quota work) noexcept -> outcome
  {
    auto const start = state_.begin(input.size(), final, work);
    if (auto const *error = start.error_if()) { return outcome::fail(*error); }
    if (input.size() > limits_.max_input_bytes_ - state_.progress_.input_bytes_) {
      return state_.finish(outcome::fail({ errc::input_limit_exceeded, field::input }));
    }
    codec::step_io pages{ .state_ = state_, .input_ = input, .output_ = output };
    while (work-- != 0) {
      auto const result = advance(pages);
      if (!result.has_value() || *result.value_if() != step_status::yielded) { return state_.finish(result); }
    }
    return more();
  }

  auto cancel() noexcept -> outcome { return state_.cancel(); }

  // cppcheck-suppress returnByReference
  [[nodiscard]] auto progress() const noexcept -> decode_progress { return state_.progress_; }

  [[nodiscard]] auto info() const noexcept -> header const & { return info_; }

  [[nodiscard]] auto palette() const noexcept -> std::span<image::rgba8 const>
  { return std::span(palette_).first(colors_); }

  [[nodiscard]] auto transparency_key() const noexcept -> std::optional<dacoexec::png::transparent_sample>
  { return key_; }

  [[nodiscard]] auto zlib_error() const noexcept -> std::optional<failure> { return child_error_; }
};
}// namespace dacoexec::detail::png

namespace dacoexec::png {
inline constexpr unsigned decoder_revision = 1;
using decoder = detail::png::reader;
}// namespace dacoexec::png
#endif
