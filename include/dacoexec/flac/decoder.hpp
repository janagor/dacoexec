//! Strict native FLAC reader. Delivers CRC-checked signed little-endian PCM.
#ifndef DACOEXEC_FLAC_DECODER_HPP
#define DACOEXEC_FLAC_DECODER_HPP
#include <dacoexec/detail/bit/input.hpp>
#include <dacoexec/detail/flac/md5.hpp>
#include <dacoexec/detail/flac/subframe.hpp>
#include <dacoexec/detail/flac/wire.hpp>// IWYU pragma: export

namespace dacoexec::detail::flac {
// NOLINTBEGIN(cppcoreguidelines-avoid-magic-numbers,readability-magic-numbers) RFC 9639 STREAMINFO fields.
constexpr auto check_prefix(bytes file) noexcept -> status
{
  if (!std::ranges::equal(file.first(4), marker)) {
    return status::fail({ errc::invalid_archive, field::signature, 0 });
  }
  if ((file.subspan(4).front() & std::byte{ 127 }) != std::byte{}) {
    return status::fail({ errc::invalid_archive, field::block_type, 33 });
  }
  if (value(file.subspan(5, 3)) != stream_info_bytes) {
    return status::fail({ errc::invalid_archive, field::payload_size, 40 });
  }
  return status::success();
}

constexpr auto parse_stream_info(bytes file) noexcept -> result<stream_info>
{
  using parsed = result<stream_info>;
  stream_info info{};
  info.min_block_ = support::read_be<std::uint16_t>(file.subspan(8).first<2>());
  info.max_block_ = support::read_be<std::uint16_t>(file.subspan(10).first<2>());
  info.min_frame_bytes_ = value(file.subspan(12, 3));
  info.max_frame_bytes_ = value(file.subspan(15, 3));
  if (info.min_block_ < minimum_block) { return parsed::fail({ errc::invalid_archive, field::block_count, 64 }); }
  if (info.max_block_ < info.min_block_) { return parsed::fail({ errc::invalid_archive, field::block_count, 80 }); }
  if (info.max_frame_bytes_ != 0 && info.min_frame_bytes_ > info.max_frame_bytes_) {
    return parsed::fail({ errc::invalid_archive, field::payload_size, 120 });
  }
  bit::input reader;
  auto const reset = reader.reset(file.subspan(18, 8), 64);
  if (auto const *bad = reset.error_if()) { return parsed::fail(*bad); }
  auto const rate = reader.read_bits(20);
  if (auto const *bad = rate.error_if()) { return parsed::fail(*bad); }
  auto const channels = reader.read_bits(3);
  if (auto const *bad = channels.error_if()) { return parsed::fail(*bad); }
  auto const depth = reader.read_bits(5);
  if (auto const *bad = depth.error_if()) { return parsed::fail(*bad); }
  auto const frames = reader.read_bits(36);
  if (auto const *bad = frames.error_if()) { return parsed::fail(*bad); }
  auto &format = info.format_;
  format.sample_rate_ = static_cast<unsigned>(*rate.value_if());
  format.channels_ = 1 + static_cast<unsigned>(*channels.value_if());
  format.bits_per_sample_ = 1 + static_cast<unsigned>(*depth.value_if());
  format.sample_frames_ = *frames.value_if();
  if (format.sample_rate_ == 0) { return parsed::fail({ errc::unsupported_coder, field::method, 144 }); }
  if (format.bits_per_sample_ < min_depth) { return parsed::fail({ errc::invalid_archive, field::flags, 167 }); }
  std::ranges::copy(file.subspan(26, 16), info.md5_.begin());
  return parsed::success(info);
}

// NOLINTEND(cppcoreguidelines-avoid-magic-numbers,readability-magic-numbers)
}// namespace dacoexec::detail::flac

namespace dacoexec::flac {
[[nodiscard]] constexpr auto inspect(std::span<std::byte const> file) noexcept -> result<stream_info>
{
  if (file.size() >= detail::flac::octet) {
    auto const prefix = detail::flac::check_prefix(file);
    if (auto const *bad = prefix.error_if()) { return result<stream_info>::fail(*bad); }
  }
  if (file.size() < detail::flac::header_bytes) {
    return result<stream_info>::fail({ errc::truncated_input, field::input, file.size() * detail::flac::octet });
  }
  return detail::flac::parse_stream_info(file);
}
}// namespace dacoexec::flac

namespace dacoexec::detail::flac {
// NOLINTBEGIN(cppcoreguidelines-avoid-magic-numbers,readability-magic-numbers) RFC 9639 metadata and frame fields.
class reader
{
  enum class stage : std::uint8_t {
    prefix,
    stream,
    metadata,
    skip,
    boundary,
    sync,
    header,
    body,
    padding,
    footer,
    compact,
    drain
  };
  stage next_ = stage::prefix;
  codec::session state_{};
  limits limits_{};
  stream_info info_{};
  pcm::geometry geometry_{};
  samples data_{};
  std::array<std::byte, header_bytes> buffer_{};
  std::size_t filled_{};
  bool last_{};
  bool seek_table_{};
  bool comments_{};
  bool cuesheet_{};
  bool padding_{};
  std::size_t skip_{};
  std::uint64_t start_{};
  std::uint64_t sample_frames_{};
  frame_header frame_{};
  header_fields fields_{};
  bool short_{};
  unsigned fixed_block_{};
  bit_state bits_{};
  subframe subframe_{};
  unsigned channel_{};
  std::array<unsigned, pcm::maximum_channels> wasted_{};
  unsigned index_{};
  std::size_t sent_{};
  md5 checksum_{};
  bool verified_{};

  auto metadata() noexcept -> outcome
  {
    auto const position = state_.progress_.bit_offset_ - 32;
    auto const tag = std::to_integer<unsigned>(buffer_.front());
    last_ = (tag & 128U) != 0;
    auto const kind = tag & 127U;
    skip_ = value(bytes(buffer_).subspan(1, 3));
    if (kind == 0 || kind == 127 || (kind == 3 && seek_table_) || (kind == 4 && comments_)
        || (kind == 5 && cuesheet_)) {
      return outcome::fail({ errc::invalid_archive, field::block_type, position + 1 });
    }
    // A cuesheet has a 396-byte fixed header. A picture has eight
    // 32-bit fields even when all variable-length strings are empty.
    if ((kind == 2 && skip_ < 4) || (kind == 3 && skip_ % 18 != 0) || (kind == 4 && skip_ < 8)
        || (kind == 5 && skip_ < 396) || (kind == 6 && skip_ < 32)) {
      return outcome::fail({ errc::invalid_archive, field::payload_size, position + 8 });
    }
    if (state_.progress_.input_bytes_ - marker.size() + skip_ > limits_.max_metadata_bytes_) {
      return outcome::fail({ errc::capacity_exceeded, field::extra, position + 8 });
    }
    seek_table_ |= kind == 3;
    comments_ |= kind == 4;
    cuesheet_ |= kind == 5;
    padding_ = kind == 1;
    next_ = stage::skip;
    return more();
  }

  auto skip(codec::step_io &pages) noexcept -> outcome
  {
    if (skip_ == 0) {
      next_ = last_ ? stage::boundary : stage::metadata;
      return more();
    }
    if (pages.input_.empty()) { return pages.missing(errc::truncated_input, field::input); }
    auto const count = std::min({ skip_, pages.input_.size(), codec::step_slice });
    if (padding_) {
      auto const part = pages.input_.first(count);
      auto const bad = std::ranges::find_if(part, [](std::byte byte) -> bool { return byte != std::byte{}; });
      if (bad != part.end()) {
        auto const prefix = pages.consume(static_cast<std::size_t>(bad - part.begin()));
        if (auto const *error = prefix.error_if()) { return outcome::fail(*error); }
        return outcome::fail({ errc::invalid_archive, field::padding, state_.progress_.bit_offset_ });
      }
    }
    auto const consumed = pages.consume(count);
    if (auto const *bad = consumed.error_if()) { return outcome::fail(*bad); }
    skip_ -= count;
    return more();
  }

  auto stream() noexcept -> outcome
  {
    auto const parsed = parse_stream_info(buffer_);
    if (auto const *bad = parsed.error_if()) { return outcome::fail(*bad); }
    info_ = *parsed.value_if();
    auto const &format = info_.format_;
    if (format.channels_ > limits_.max_channels_) {
      return outcome::fail({ errc::capacity_exceeded, field::flags, 164 });
    }
    if (format.sample_rate_ > limits_.max_sample_rate_) {
      return outcome::fail({ errc::capacity_exceeded, field::method, 144 });
    }
    if (format.sample_frames_ > limits_.max_samples_ / format.channels_) {
      return outcome::fail({ errc::capacity_exceeded, field::plain_size, 172 });
    }
    auto const measured = pcm::measure(format);
    if (auto const *bad = measured.error_if()) { return outcome::fail(*bad); }
    geometry_ = *measured.value_if();
    if (geometry_.packed_bytes_ > limits_.max_output_bytes_) {
      return outcome::fail({ errc::output_limit_exceeded, field::output, 172 });
    }
    data_.channels_ = format.channels_;
    next_ = (buffer_.at(4) & std::byte{ 128 }) == std::byte{} ? stage::metadata : stage::boundary;
    return more();
  }

  auto boundary(codec::step_io &pages) noexcept -> outcome
  {
    auto const total = info_.format_.sample_frames_;
    if (pages.input_.empty()) {
      if (!state_.final_) { return outcome::success(step_status::need_input); }
      if (total != 0 && total != sample_frames_) { return pages.missing(errc::truncated_input, field::plain_size); }
      if (info_.md5_ != digest{}) {
        if (checksum_.finish() != info_.md5_) {
          return outcome::fail({ errc::checksum_mismatch, field::checksum, md5_offset });
        }
        verified_ = true;
      }
      return outcome::success(step_status::done);
    }
    if (short_ || (total != 0 && total == sample_frames_)) {
      return outcome::fail({ errc::invalid_frame, field::end_of_stream, state_.progress_.bit_offset_ });
    }
    if (state_.progress_.frames_ >= limits_.max_frames_) {
      return outcome::fail({ errc::capacity_exceeded, field::frame_count });
    }
    start_ = state_.progress_.bit_offset_;
    next_ = stage::sync;
    return more();
  }

  auto begin_frame() noexcept -> outcome
  {
    auto const header = bytes(buffer_).first(fields_.extent());
    auto const parsed = parse_header(header, fields_, info_, start_);
    if (auto const *bad = parsed.error_if()) { return outcome::fail(*bad); }
    auto &progress = state_.progress_;
    if (progress.frames_ != 0 && parsed.value_if()->variable_ != frame_.variable_) {
      return outcome::fail({ errc::invalid_frame, field::flags, start_ + 15 });
    }
    frame_ = *parsed.value_if();
    if (frame_.number_ != (frame_.variable_ ? sample_frames_ : progress.frames_)) {
      return outcome::fail({ errc::invalid_frame, field::integer, start_ + 32 });
    }
    auto const count = frame_.block_;
    if (!frame_.variable_ && fixed_block_ == 0) { fixed_block_ = count; }
    auto const total = info_.format_.sample_frames_;
    if ((!frame_.variable_ && count > fixed_block_) || (total != 0 && count > total - sample_frames_)) {
      return outcome::fail({ errc::invalid_frame, field::block_count, start_ + 16 });
    }
    short_ = count < info_.min_block_ || (!frame_.variable_ && count < fixed_block_);
    if (count > limits_.max_block_size_ || count > (limits_.max_samples_ / data_.channels_) - sample_frames_) {
      return outcome::fail({ errc::capacity_exceeded, field::block_count, start_ + 16 });
    }
    auto const size = count * geometry_.frame_bytes_;
    if (size > limits_.max_output_bytes_ - progress.reserved_bytes_) {
      return outcome::fail({ errc::output_limit_exceeded, field::output, start_ + 16 });
    }
    progress.reserved_bytes_ += size;
    bits_ = { .crc_ = support::extend_flac_crc16(0, header) };
    channel_ = 0;
    subframe_.reset(frame_, channel_, info_.format_.bits_per_sample_);
    next_ = stage::body;
    return more();
  }

  auto body(codec::step_io &pages) noexcept -> outcome
  {
    input source{ .pages_ = pages, .bits_ = bits_ };
    if (next_ == stage::padding) {
      auto const position = source.position();
      std::uint64_t alignment{};
      if (source.read(bits_.pending_, alignment)) {
        if (alignment != 0) { return outcome::fail({ errc::invalid_frame, field::padding, position }); }
        next_ = stage::footer;
      }
    } else if (subframe_.advance(source, data_)) {
      wasted_.at(channel_) = subframe_.wasted_bits();
      if (++channel_ < data_.channels_) {
        subframe_.reset(frame_, channel_, info_.format_.bits_per_sample_);
      } else {
        next_ = stage::padding;
      }
    }
    return source.result_;
  }

  auto footer() noexcept -> outcome
  {
    auto const position = state_.progress_.bit_offset_;
    if (value(bytes(buffer_).first(2)) != bits_.crc_) {
      return outcome::fail({ errc::checksum_mismatch, field::checksum, position - 16 });
    }
    auto const length = (position - start_) / octet;
    if (length < info_.min_frame_bytes_ || (info_.max_frame_bytes_ != 0 && length > info_.max_frame_bytes_)) {
      return outcome::fail({ errc::invalid_frame, field::payload_size });
    }
    index_ = 0;
    next_ = stage::compact;
    return more();
  }

  // Read every channel before packing into the front of the same workspace.
  // Restored samples occupy at most 33 bits. Even invalid stereo pairs fit int64_t.
  auto restore() noexcept -> bool
  {
    std::array<std::int64_t, pcm::maximum_channels> row{};
    for (unsigned ch = 0; ch < data_.channels_; ++ch) {
      row.at(ch) = data_.read(index_, ch) * static_cast<std::int64_t>(std::uint64_t{ 1 } << wasted_.at(ch));
    }
    auto &first = row.front();
    auto &second = row.at(1);
    if (frame_.assignment_ == side_left) { second = first - second; }
    if (frame_.assignment_ == mid_side) {
      auto const side = second;
      // NOLINTNEXTLINE(hicpp-signed-bitwise) C++20 arithmetic shift rounds down as required by FLAC.
      second = first - (side >> 1);
      first = side;
    }
    if (frame_.assignment_ == side_right || frame_.assignment_ == mid_side) { first += second; }
    auto dest = data_.scratch_.subspan(std::size_t{ index_ } * geometry_.frame_bytes_);
    for (auto const sample : std::span(row).first(data_.channels_)) {
      if (!fits(sample, info_.format_.bits_per_sample_)) { return false; }
      auto const packed = pack(sample);
      std::ranges::copy(bytes(packed).first(geometry_.sample_bytes_), dest.begin());
      dest = dest.subspan(geometry_.sample_bytes_);
    }
    return true;
  }

  auto compact() noexcept -> outcome
  {
    auto &progress = state_.progress_;
    constexpr unsigned batch = 64;
    auto const begin = index_ * geometry_.frame_bytes_;
    auto const end = std::min(index_ + batch, frame_.block_);
    for (; index_ < end; ++index_) {
      if (!restore()) { return outcome::fail({ errc::invalid_payload, field::integer }); }
    }
    auto const part = data_.scratch_.subspan(begin, (end * geometry_.frame_bytes_) - begin);
    if (info_.md5_ != digest{}) { checksum_.update(part); }
    progress.decoded_bytes_ += part.size();
    if (index_ == frame_.block_) {
      sample_frames_ += frame_.block_;
      progress.verified_bytes_ = progress.decoded_bytes_;
      ++progress.frames_;
      ++progress.blocks_;
      sent_ = 0;
      next_ = stage::drain;
    }
    return more();
  }

  auto drain(codec::step_io &pages) noexcept -> outcome
  {
    if (pages.output_.empty()) { return outcome::success(step_status::need_output); }
    auto const payload = data_.scratch_.first(std::size_t{ frame_.block_ } * geometry_.frame_bytes_);
    auto const drained = pages.drain(payload.subspan(sent_));
    if (auto const *bad = drained.error_if()) { return outcome::fail(*bad); }
    sent_ += *drained.value_if();
    if (sent_ == payload.size()) { next_ = stage::boundary; }
    return more();
  }

  [[nodiscard]] auto extent() const noexcept -> std::size_t
  {
    switch (next_) {
    case stage::prefix:
      return 8;
    case stage::stream:
      return buffer_.size();
    case stage::metadata:
      return 4;
    case stage::sync:
      return 5;
    case stage::header:
      return fields_.extent();
    default:
      return 2;
    }
  }

  auto framing(codec::step_io &pages) noexcept -> outcome
  {
    if (pages.input_.empty()) { return pages.missing(errc::truncated_input, field::input); }
    auto const count = std::min(extent() - filled_, pages.input_.size());
    std::ranges::copy(pages.input_.first(count), page(buffer_).subspan(filled_).begin());
    auto const consumed = pages.consume(count);
    if (auto const *bad = consumed.error_if()) { return outcome::fail(*bad); }
    filled_ += count;
    if (filled_ != extent()) { return more(); }
    if (next_ == stage::prefix) {
      auto const prefix = check_prefix(buffer_);
      if (auto const *bad = prefix.error_if()) { return outcome::fail(*bad); }
      if (limits_.max_metadata_bytes_ < header_bytes - marker.size()) {
        return outcome::fail({ errc::capacity_exceeded, field::extra, 40 });
      }
      next_ = stage::stream;
      return more();
    }
    if (next_ == stage::sync) {
      auto const parsed = header_size(buffer_, start_);
      if (auto const *bad = parsed.error_if()) { return outcome::fail(*bad); }
      fields_ = *parsed.value_if();
      next_ = stage::header;
      return more();
    }
    filled_ = 0;
    if (next_ == stage::stream) { return stream(); }
    if (next_ == stage::metadata) { return metadata(); }
    if (next_ == stage::header) { return begin_frame(); }
    return footer();
  }

  auto advance(codec::step_io &pages) noexcept -> outcome
  {
    switch (next_) {
    case stage::skip:
      return skip(pages);
    case stage::boundary:
      return boundary(pages);
    case stage::body:
    case stage::padding:
      return body(pages);
    case stage::compact:
      return compact();
    case stage::drain:
      return drain(pages);
    default:
      return framing(pages);
    }
  }

public:
  using limits_type = limits;

  [[nodiscard]] static constexpr auto workspace_size(limits policy = {}) noexcept -> std::size_t
  {
    if (policy.max_channels_ == 0 || policy.max_channels_ > pcm::maximum_channels || policy.max_block_size_ == 0
        || policy.max_block_size_ > maximum_block) {
      return 0;
    }
    return std::size_t{ policy.max_channels_ } * policy.max_block_size_ * sizeof(std::uint64_t);
  }

  auto reset(limits policy, page workspace) noexcept -> status
  {
    *this = {};
    auto const size = workspace_size(policy);
    if (size == 0) { return status::fail({ errc::invalid_argument, field::limits }); }
    if (workspace.size() < size) { return status::fail({ errc::capacity_exceeded, field::workspace }); }
    limits_ = policy;
    data_.scratch_ = workspace.first(size);
    state_.reset();
    return status::success();
  }

  auto step(bytes source, bool final, page output, work_quota work) noexcept -> outcome
  {
    auto const started = state_.begin(source.size(), final, work);
    if (auto const *bad = started.error_if()) { return outcome::fail(*bad); }
    auto const left = limits_.max_input_bytes_ - state_.progress_.input_bytes_;
    auto const offered = source.first(static_cast<std::size_t>(std::min<std::uint64_t>(left, source.size())));
    auto const clipped = offered.size() != source.size();
    if (clipped) { state_.final_ = false; }
    codec::step_io pages{ .state_ = state_, .input_ = offered, .output_ = output };
    auto result = more();
    while (work-- != 0) {
      result = advance(pages);
      if (!result.has_value() || *result.value_if() != step_status::yielded) { break; }
    }
    state_.final_ = final;
    if (clipped && result.has_value() && *result.value_if() == step_status::need_input) {
      result = outcome::fail({ errc::input_limit_exceeded, field::input });
    }
    return state_.finish(result);
  }

  auto cancel() noexcept -> outcome { return state_.cancel(); }

  // cppcheck-suppress returnByReference
  [[nodiscard]] auto progress() const noexcept -> decode_progress { return state_.progress_; }

  [[nodiscard]] auto info() const noexcept -> stream_info const & { return info_; }

  [[nodiscard]] auto md5_verified() const noexcept -> bool { return verified_; }

  [[nodiscard]] auto sample_frames() const noexcept -> std::uint64_t { return sample_frames_; }
};

// NOLINTEND(cppcoreguidelines-avoid-magic-numbers,readability-magic-numbers)
}// namespace dacoexec::detail::flac

namespace dacoexec::flac {
inline constexpr unsigned decoder_revision = 1;
using decoder = detail::flac::reader;
}// namespace dacoexec::flac
#endif
