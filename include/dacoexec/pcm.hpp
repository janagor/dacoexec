//! Explicit signed PCM sample layout. Counts refer to sample frames across all channels.
#ifndef DACOEXEC_PCM_HPP
#define DACOEXEC_PCM_HPP
#include <cstddef>
#include <cstdint>
#include <dacoexec/result.hpp>
#include <limits>
#include <span>

namespace dacoexec::pcm {
enum class interleaving : std::uint8_t { interleaved, planar };
inline constexpr unsigned maximum_channels = 8;
inline constexpr unsigned maximum_depth = 32;
inline constexpr unsigned default_rate = 44100;
inline constexpr unsigned default_depth = 16;

struct layout
{
  std::uint64_t sample_frames_{};
  unsigned channels_ = 2;
  unsigned sample_rate_ = default_rate;
  unsigned bits_per_sample_ = default_depth;
  interleaving order_ = interleaving::interleaved;
  constexpr auto operator==(layout const &) const noexcept -> bool = default;
};

struct geometry
{
  unsigned sample_bytes_{};
  unsigned frame_bytes_{};
  std::uint64_t packed_bytes_{};
};

struct view
{
  layout format_{};
  std::span<std::int32_t const> samples_;
};

[[nodiscard]] constexpr auto measure(layout format) noexcept -> result<geometry>
{
  using measured = result<geometry>;
  if (format.channels_ == 0 || format.channels_ > maximum_channels || format.sample_rate_ == 0
      || format.bits_per_sample_ == 0 || format.bits_per_sample_ > maximum_depth
      || format.order_ > interleaving::planar) {
    return measured::fail({ errc::invalid_argument, field::flags });
  }
  constexpr unsigned octet = 8;
  auto const width = (format.bits_per_sample_ + octet - 1) / octet;
  auto const frame = width * format.channels_;
  if (format.sample_frames_ > std::numeric_limits<std::uint64_t>::max() / frame) {
    return measured::fail({ errc::numeric_overflow, field::plain_size });
  }
  return measured::success(
    { .sample_bytes_ = width, .frame_bytes_ = frame, .packed_bytes_ = format.sample_frames_ * frame });
}

[[nodiscard]] constexpr auto measure(view data) noexcept -> result<geometry>
{
  auto const checked = measure(data.format_);
  if (!checked.has_value()) { return checked; }
  if (data.samples_.size() != data.format_.sample_frames_ * data.format_.channels_) {
    return result<geometry>::fail({ errc::invalid_argument, field::plain_size });
  }
  return checked;
}
}// namespace dacoexec::pcm
#endif
