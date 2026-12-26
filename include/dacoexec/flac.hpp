//! Native FLAC stream and typed PCM writer.
#ifndef DACOEXEC_FLAC_HPP
#define DACOEXEC_FLAC_HPP
#include <dacoexec/detail/codec/encode_io.hpp>
#include <dacoexec/detail/flac/encode.hpp>
#include <dacoexec/flac_decoder.hpp>// IWYU pragma: export

namespace dacoexec::flac {
inline constexpr unsigned default_block_size = 4096;

struct encode_options
{
  std::size_t block_size_ = default_block_size;// Sample frames, not bytes.
  std::uint64_t max_input_bytes_ = std::numeric_limits<std::uint64_t>::max();
  std::uint64_t max_output_bytes_ = std::numeric_limits<std::uint64_t>::max();
  pcm::layout format_{};
  digest md5_{};
};
}// namespace dacoexec::flac

namespace dacoexec::detail::flac {
using dacoexec::flac::encode_options;
using codec::encode_result;

constexpr auto validate(encode_options options) noexcept -> result<pcm::geometry>
{
  auto const &format = options.format_;
  if (options.block_size_ < minimum_block || options.block_size_ > maximum_block
      || format.sample_frames_ > maximum_samples || format.sample_rate_ > maximum_rate
      || format.bits_per_sample_ < min_depth || format.order_ != pcm::interleaving::interleaved) {
    return result<pcm::geometry>::fail({ errc::invalid_argument, field::limits });
  }
  auto const checked = pcm::measure(format);
  if (checked.has_value() && checked.value_if()->packed_bytes_ > options.max_input_bytes_) {
    return result<pcm::geometry>::fail({ errc::input_limit_exceeded, field::input });
  }
  return checked;
}

// NOLINTBEGIN(cppcoreguidelines-avoid-magic-numbers,readability-magic-numbers) STREAMINFO field layout.
inline auto stream_header(encode_options options) noexcept -> std::array<std::byte, header_bytes>
{
  std::array<std::byte, header_bytes> header{};
  auto destination = std::span(header);
  std::ranges::copy(marker, destination.begin());
  header.at(4) = std::byte{ 128 };
  header.at(7) = std::byte{ stream_info_bytes };
  auto const block = support::write_be(static_cast<std::uint16_t>(options.block_size_));
  std::ranges::copy(block, destination.subspan(8).begin());
  std::ranges::copy(block, destination.subspan(10).begin());
  auto const &format = options.format_;
  auto const packed = (std::uint64_t{ format.sample_rate_ } << 44U) | (std::uint64_t{ format.channels_ - 1 } << 41U)
                      | (std::uint64_t{ format.bits_per_sample_ - 1 } << 36U) | format.sample_frames_;
  std::ranges::copy(support::write_be(packed), destination.subspan(18).begin());
  std::ranges::copy(options.md5_, destination.subspan(26).begin());
  return header;
}

// NOLINTEND(cppcoreguidelines-avoid-magic-numbers,readability-magic-numbers)

template<class Output> struct writer
{
  Output output_;
  encode_options options_;
  pcm::geometry geometry_;
  frame_writer encoder_{};
  md5 checksum_{};
  std::uint64_t frames_{};
  std::uint64_t samples_{};

  auto start() -> status { return output_.write(stream_header(options_)); }

  auto write(bytes part, bool /* final */) -> status
  {
    auto const count = part.size() / geometry_.frame_bytes_;
    auto const total = options_.format_.sample_frames_;
    if (part.size() % geometry_.frame_bytes_ != 0 || (total != 0 && count > total - samples_)) {
      return status::fail({ errc::invalid_argument, field::plain_size });
    }
    constexpr auto max_frame = std::numeric_limits<std::int32_t>::max();
    if (frames_ > max_frame) { return status::fail({ errc::numeric_overflow, field::frame_count }); }
    auto const encoded = encoder_.encode(part, options_.format_, geometry_, frames_);
    if (!encoded.has_value()) { return encoded; }
    if (options_.md5_ != digest{}) { checksum_.update(part); }
    samples_ += count;
    ++frames_;
    return output_.write(encoder_.output_);
  }

  auto finish(encode_statistics &stats) noexcept -> status
  {
    if (options_.format_.sample_frames_ != 0 && samples_ != options_.format_.sample_frames_) {
      return status::fail({ errc::invalid_argument, field::plain_size });
    }
    if (options_.md5_ != digest{} && options_.md5_ != checksum_.finish()) {
      return status::fail({ errc::checksum_mismatch, field::checksum });
    }
    stats.blocks_ = stats.frames_;
    return status::success();
  }
};

struct packed_reader
{
  pcm::view source_;
  unsigned width_{};
  std::size_t next_{};

  [[nodiscard]] auto read(std::size_t index) const noexcept -> std::int32_t
  {
    auto const &format = source_.format_;
    if (format.order_ == pcm::interleaving::planar) {
      auto const channel = index % format.channels_;
      auto const frame = index / format.channels_;
      index = (channel * (source_.samples_.size() / format.channels_)) + frame;
    }
    return source_.samples_.subspan(index).front();
  }

  // The host loop requests complete blocks. The input limit has already
  // admitted all known samples, so a last, smaller page also fits.
  auto operator()(page output) noexcept -> read_result
  {
    auto const count = std::min(output.size() / width_, source_.samples_.size() - next_);
    for (std::size_t i = 0; i < count; ++i) {
      auto const packed = pack(read(next_++));
      std::ranges::copy(bytes(packed).first(width_), output.begin());
      output = output.subspan(width_);
    }
    return { .count_ = count * width_, .final_ = next_ == source_.samples_.size() };
  }
};
}// namespace dacoexec::detail::flac

namespace dacoexec::flac {
template<encode_source Source, encode_sink Sink>
// NOLINTNEXTLINE(cppcoreguidelines-missing-std-forward) Borrow callbacks as lvalues.
[[nodiscard]] auto encode(Source &&source, Sink &&sink, encode_options options = {}, std::stop_token const &stop = {})
  -> result<encode_statistics>
{
  auto const checked = detail::flac::validate(options);
  if (auto const *bad = checked.error_if()) { return result<encode_statistics>::fail(*bad); }
  auto const geometry = *checked.value_if();
  auto scaled = options;
  scaled.block_size_ *= geometry.frame_bytes_;
  constexpr auto maximum = std::size_t{ maximum_block } * pcm::maximum_channels * sizeof(std::int32_t);
  return detail::codec::encode_stream(
    source, sink, scaled, std::stop_token{ stop }, { .maximum_ = maximum }, [options, geometry](auto output) -> auto {
      return detail::flac::writer{ output, options, geometry };
    });
}

template<encode_sink Sink>
// NOLINTNEXTLINE(cppcoreguidelines-missing-std-forward) Borrow callback as an lvalue.
[[nodiscard]] auto encode(pcm::view source, Sink &&sink, encode_options options = {}, std::stop_token const &stop = {})
  -> result<encode_statistics>
{
  using outcome = result<encode_statistics>;
  options.format_ = source.format_;
  options.format_.order_ = pcm::interleaving::interleaved;
  auto const geometry = detail::flac::validate(options);
  if (auto const *bad = geometry.error_if()) { return outcome::fail(*bad); }
  auto const checked = pcm::measure(source);
  if (auto const *bad = checked.error_if()) { return outcome::fail(*bad); }
  auto const width = geometry.value_if()->sample_bytes_;
  detail::flac::packed_reader read{ .source_ = source, .width_ = width };
  detail::flac::md5 checksum;
  for (std::size_t i = 0; i < source.samples_.size(); ++i) {
    if (stop.stop_requested()) { return outcome::success({}); }
    auto const sample = read.read(i);
    if (!detail::flac::fits(sample, source.format_.bits_per_sample_)) {
      return outcome::fail({ errc::invalid_argument, field::integer });
    }
    auto const packed = detail::flac::pack(sample);
    checksum.update(std::span(packed).first(width));
  }
  auto const expected = checksum.finish();
  if (options.md5_ != digest{} && options.md5_ != expected) {
    return outcome::fail({ errc::checksum_mismatch, field::checksum });
  }
  options.md5_ = expected;
  return encode(read, sink, options, stop);
}
}// namespace dacoexec::flac
#endif
