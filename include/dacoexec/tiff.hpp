//! Native TIFF writer for a single image or a sequence of pages.
#ifndef DACOEXEC_TIFF_HPP
#define DACOEXEC_TIFF_HPP
#include <dacoexec/detail/tiff/writer.hpp>// IWYU pragma: export
#include <dacoexec/tiff_decoder.hpp>// IWYU pragma: export

namespace dacoexec::tiff {
// NOLINTBEGIN(cppcoreguidelines-missing-std-forward) Borrow the sink as an lvalue.
template<encode_sink Sink>
[[nodiscard]] auto
  encode(std::span<image::view const> pages, Sink &&sink, encode_options options = {}, std::stop_token const &stop = {})
    -> result<encode_statistics>
{
  detail::tiff::writer writer{ sink, options, stop };
  return writer.encode(pages);
}

template<encode_sink Sink>
[[nodiscard]] auto encode(image::view page, Sink &&sink, encode_options options = {}, std::stop_token const &stop = {})
  -> result<encode_statistics>
{ return encode(std::span(&page, 1), sink, options, stop); }

// NOLINTEND(cppcoreguidelines-missing-std-forward)
}// namespace dacoexec::tiff
#endif
