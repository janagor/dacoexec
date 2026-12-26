//! Indexed GIF89a encoding and strict GIF87a/GIF89a compositing.
#ifndef DACOEXEC_GIF_HPP
#define DACOEXEC_GIF_HPP
#include <dacoexec/detail/gif/writer.hpp>// IWYU pragma: export
#include <dacoexec/gif_decoder.hpp>// IWYU pragma: export
#include <limits>
#include <type_traits>

namespace dacoexec::gif {
// NOLINTBEGIN(cppcoreguidelines-missing-std-forward) Borrow callbacks as lvalues.
template<encode_sink Sink>
[[nodiscard]] auto encode(screen logical,
  std::span<frame const> frames,
  Sink &&sink,
  encode_options options = {},
  std::stop_token const &stop = {}) -> result<encode_statistics>
{
  detail::gif::writer<std::remove_reference_t<Sink>> stream(sink, options, stop);
  return stream.run(logical, frames);
}

template<encode_sink Sink>
[[nodiscard]] auto
  encode(image::view raster, Sink &&sink, encode_options options = {}, std::stop_token const &stop = {})
    -> result<encode_statistics>
{
  constexpr auto maximum = std::numeric_limits<std::uint16_t>::max();
  if (raster.layout_.width_ > maximum || raster.layout_.height_ > maximum) {
    return result<encode_statistics>::fail({ errc::invalid_argument, field::plain_size });
  }
  screen const logical{ .width_ = static_cast<std::uint16_t>(raster.layout_.width_),
    .height_ = static_cast<std::uint16_t>(raster.layout_.height_),
    .palette_ = raster.palette_,
    .repeats_ = {} };
  raster.palette_ = {};
  std::array const frames{ frame{ .raster_ = raster } };
  return encode(logical, frames, sink, options, stop);
}

// NOLINTEND(cppcoreguidelines-missing-std-forward)
}// namespace dacoexec::gif
#endif
