//! Native LZMA1 encoding with bounded input pages and optional .lzma framing.
#ifndef DACOEXEC_LZMA_HPP
#define DACOEXEC_LZMA_HPP
#include <dacoexec/detail/lzma/encode.hpp>
#include <dacoexec/lzma_decoder.hpp>// IWYU pragma: export

namespace dacoexec::lzma {
struct encode_options
{
  std::size_t block_size_ = detail::lzma::search_window;
  std::uint64_t max_input_bytes_ = detail::lzma::unknown;
  std::uint64_t max_output_bytes_ = detail::lzma::unknown;
  properties properties_{};
  std::optional<std::uint64_t> size_ = std::nullopt;
  bool raw_ = false;
  bool end_marker_ = true;
};

template<encode_source Source, encode_sink Sink>
// NOLINTNEXTLINE(cppcoreguidelines-missing-std-forward) Borrow callbacks as lvalues.
[[nodiscard]] auto encode(Source &&source, Sink &&sink, encode_options options = {}, std::stop_token const &stop = {})
  -> result<encode_statistics>
{
  if (!detail::lzma::valid(options.properties_)) {
    return result<encode_statistics>::fail({ errc::invalid_argument, field::flags });
  }
  if ((!options.size_ && !options.end_marker_) || (!options.raw_ && options.size_ == detail::lzma::unknown)) {
    return result<encode_statistics>::fail({ errc::invalid_argument, field::plain_size });
  }
  if (options.size_ && *options.size_ > options.max_input_bytes_) {
    return result<encode_statistics>::fail({ errc::input_limit_exceeded, field::input });
  }
  return detail::codec::encode_stream(source,
    sink,
    options,
    std::stop_token{ stop },
    { .maximum_ = detail::lzma::search_window, .last_block_ = true },
    [options](auto output) -> auto {
      return detail::lzma::writer{ output,
        raw_stream{ .properties_ = options.properties_, .size_ = options.size_ },
        options.raw_,
        options.end_marker_ };
    });
}
}// namespace dacoexec::lzma
#endif
