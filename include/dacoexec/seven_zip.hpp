//! Native non-solid 7z output.
#ifndef DACOEXEC_SEVEN_ZIP_HPP
#define DACOEXEC_SEVEN_ZIP_HPP
#include <dacoexec/detail/seven_zip/writer.hpp>// IWYU pragma: export
#include <dacoexec/seven_zip_decoder.hpp>// IWYU pragma: export

namespace dacoexec::seven_zip {
template<encode_sink Sink>
// NOLINTBEGIN(cppcoreguidelines-missing-std-forward) Borrow the sink as an lvalue.
[[nodiscard]] auto
  encode(std::span<file const> inputs, Sink &&sink, encode_options options = {}, std::stop_token const &stop = {})
    -> result<encode_statistics>
{
  detail::seven_zip::writer writer{ sink, options, stop };
  return writer.encode(inputs);
}

// NOLINTEND(cppcoreguidelines-missing-std-forward)
}// namespace dacoexec::seven_zip
#endif
