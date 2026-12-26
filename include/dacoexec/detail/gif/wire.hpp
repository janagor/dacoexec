//! GIF logical screens, indexed frames and wire constants.
#ifndef DACOEXEC_DETAIL_GIF_WIRE_HPP
#define DACOEXEC_DETAIL_GIF_WIRE_HPP
#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <dacoexec/decoder.hpp>
#include <dacoexec/detail/lzw/limits.hpp>
#include <dacoexec/detail/support/endian.hpp>
#include <dacoexec/image.hpp>
#include <limits>
#include <optional>
#include <span>
#include <string_view>

namespace dacoexec::gif {
enum class disposal : std::uint8_t { unspecified, keep, background, previous };
enum class status : std::uint8_t { need_input, need_output, yielded, frame, done, cancelled };

struct limits
{
  image::limits image_{};
  std::uint64_t max_input_bytes_ = std::numeric_limits<std::uint64_t>::max();
  std::uint64_t max_output_bytes_ = std::numeric_limits<std::uint64_t>::max();
  std::uint64_t max_metadata_bytes_ = 64ULL << 20U;
  std::size_t max_workspace_bytes_ = std::numeric_limits<std::size_t>::max();
  std::uint64_t max_frames_ = 10000;
};

struct info
{
  std::uint16_t width_{};
  std::uint16_t height_{};
  std::uint16_t palette_size_{};
  std::uint8_t background_{};
  std::uint8_t aspect_{};
  std::size_t canvas_bytes_{};
  std::optional<std::uint16_t> repeats_;
};

struct control
{
  std::uint16_t delay_cs_{};
  disposal disposal_{};
  std::optional<std::uint8_t> transparent_;
};

struct frame_info
{
  std::uint16_t left_{};
  std::uint16_t top_{};
  std::uint16_t width_{};
  std::uint16_t height_{};
  std::uint16_t palette_size_{};
  bool local_{};
  bool interlaced_{};
  control control_{};
};
}// namespace dacoexec::gif

namespace dacoexec::detail::gif {
using dacoexec::gif::info;
using dacoexec::gif::frame_info;
using dacoexec::gif::limits;
using dacoexec::gif::status;
using dacoexec::gif::disposal;
using outcome = result<status>;
using bytes = std::span<std::byte const>;
inline constexpr std::size_t logical_size = 13;
inline constexpr std::size_t signature_size = 6;
inline constexpr std::size_t palette_capacity = 256;
inline constexpr unsigned max_byte = 255;
inline constexpr unsigned full_resolution = 0x70;
inline constexpr unsigned control_reserved = 0xf0;
inline constexpr unsigned image_reserved = 0x18;
inline constexpr std::size_t control_size = 6;
inline constexpr std::size_t rectangle_size = 9;

namespace screen_at {
  inline constexpr std::size_t width = 6, height = 8, flags = 10, background = 11, aspect = 12;
}

namespace rectangle_at {
  inline constexpr std::size_t left = 0, top = 2, width = 4, height = 6, flags = 8;
}

inline constexpr unsigned palette_flag = 0x80;
inline constexpr unsigned interlace_flag = 0x40;
inline constexpr unsigned extension = 0x21;
inline constexpr unsigned control_label = 0xf9;
inline constexpr unsigned application_label = 0xff;
inline constexpr unsigned plain_text = 0x01;
inline constexpr unsigned descriptor = 0x2c;
inline constexpr unsigned trailer = 0x3b;
inline constexpr unsigned octet = support::bits_per_byte;
inline constexpr unsigned channels = 4;
inline constexpr std::string_view version87 = "GIF87a";
inline constexpr std::string_view version89 = "GIF89a";
inline constexpr std::string_view netscape = "NETSCAPE2.0";
inline constexpr std::string_view animexts = "ANIMEXTS1.0";

inline auto u8(bytes data, std::size_t offset = 0) noexcept -> std::uint8_t
{ return std::to_integer<std::uint8_t>(data.subspan(offset).front()); }

inline auto u16(bytes data, std::size_t offset = 0) noexcept -> std::uint16_t
{ return support::read_u16_le(data.subspan(offset).first<2>()); }

inline auto palette_size(unsigned flags) noexcept -> std::uint16_t
{
  constexpr unsigned mask = 7;
  return (flags & palette_flag) == 0 ? 0 : static_cast<std::uint16_t>(2U << (flags & mask));
}

inline auto invalid_rectangle_field(info const &screen, frame_info const &frame) noexcept -> std::optional<std::size_t>
{
  if (frame.left_ >= screen.width_) { return rectangle_at::left; }
  if (frame.top_ >= screen.height_) { return rectangle_at::top; }
  if (frame.width_ == 0 || frame.width_ > screen.width_ - frame.left_) { return rectangle_at::width; }
  if (frame.height_ == 0 || frame.height_ > screen.height_ - frame.top_) { return rectangle_at::height; }
  return {};
}

inline auto canvas_size(std::uint16_t width, std::uint16_t height, limits const &policy) noexcept -> result<std::size_t>
{
  auto const measured =
    image::measure({ .width_ = width, .height_ = height, .order_ = image::order::rgba }, policy.image_);
  if (auto const *error = measured.error_if()) { return result<std::size_t>::fail(*error); }
  auto const size = measured.value_if()->extent_;
  if (size > policy.max_workspace_bytes_) {
    return result<std::size_t>::fail({ errc::capacity_exceeded, field::workspace });
  }
  return result<std::size_t>::success(size);
}

// GIF grows code widths after the decoder fills the last slot of the old width.
inline void grow(unsigned &width, unsigned next) noexcept
{
  if (width < lzw::code_width && next == (1U << width)) { ++width; }
}

struct rows
{
  std::size_t row_{};
  std::size_t pass_{};

  void advance(std::uint16_t height, bool interlaced) noexcept
  {
    if (!interlaced) {
      ++row_;
      return;
    }
    constexpr std::array<unsigned, 4> starts{ 0, 4, 2, 1 };
    constexpr std::array<unsigned, 4> steps{ 8, 8, 4, 2 };
    row_ += steps.at(pass_);
    while (row_ >= height && pass_ + 1 < starts.size()) { row_ = starts.at(++pass_); }
  }
};
}// namespace dacoexec::detail::gif

namespace dacoexec::gif {
[[nodiscard]] inline auto inspect(std::span<std::byte const> input, limits const &policy = {}) noexcept -> result<info>
{
  namespace wire = detail::gif;
  using checked = result<info>;
  if (wire::logical_size > policy.max_input_bytes_) {
    return checked::fail({ errc::input_limit_exceeded, field::input });
  }
  if (wire::logical_size > policy.max_metadata_bytes_) {
    return checked::fail({ errc::capacity_exceeded, field::extra });
  }
  if (policy.max_frames_ == 0) { return checked::fail({ errc::capacity_exceeded, field::frame_count }); }
  if (input.size() < wire::logical_size) {
    return checked::fail({ errc::truncated_input, field::input, input.size() * wire::octet });
  }
  auto const signature = input.first(wire::signature_size);
  if (!std::ranges::equal(signature, std::as_bytes(std::span(wire::version87)))
      && !std::ranges::equal(signature, std::as_bytes(std::span(wire::version89)))) {
    return checked::fail({ errc::invalid_archive, field::signature, 0 });
  }
  info value{};
  value.width_ = wire::u16(input, wire::screen_at::width);
  value.height_ = wire::u16(input, wire::screen_at::height);
  value.palette_size_ = wire::palette_size(wire::u8(input, wire::screen_at::flags));
  value.background_ = wire::u8(input, wire::screen_at::background);
  value.aspect_ = wire::u8(input, wire::screen_at::aspect);
  if (value.width_ == 0 || value.height_ == 0) {
    auto const offset = value.width_ == 0 ? wire::screen_at::width : wire::screen_at::height;
    return checked::fail({ errc::invalid_archive, field::plain_size, offset * wire::octet });
  }
  if (value.palette_size_ != 0 && value.background_ >= value.palette_size_) {
    return checked::fail({ errc::invalid_archive, field::dictionary, (wire::logical_size - 2) * wire::octet });
  }
  auto const measured = wire::canvas_size(value.width_, value.height_, policy);
  if (auto const *error = measured.error_if()) { return checked::fail(*error); }
  value.canvas_bytes_ = *measured.value_if();
  if (value.canvas_bytes_ > policy.max_output_bytes_) {
    return checked::fail({ errc::output_limit_exceeded, field::output });
  }
  return checked::success(value);
}
}// namespace dacoexec::gif
#endif
