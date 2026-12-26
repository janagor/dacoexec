//! Nonseekable ustar and POSIX pax writing. Only a complete result certifies the archive.
#ifndef DACOEXEC_TAR_HPP
#define DACOEXEC_TAR_HPP
#include <dacoexec/bzip2.hpp>
#include <dacoexec/detail/tar/writer.hpp>// IWYU pragma: export
#include <dacoexec/gzip.hpp>
#include <dacoexec/tar_decoder.hpp>// IWYU pragma: export

namespace dacoexec::detail::tar {
inline auto write_stream(encode_source auto &source,
  encode_sink auto &sink,
  encode_options const &options,
  std::stop_token const &stop) -> codec::encode_result
{
  using dacoexec::tar::compression;
  auto const limit = options.limits_.max_output_bytes_;
  switch (options.compression_) {
  case compression::gzip:
    return dacoexec::gzip::encode(source, sink, { .max_output_bytes_ = limit }, stop);
  case compression::bzip2:
    return dacoexec::bzip2::encode(source, sink, { .max_output_bytes_ = limit }, stop);
  case compression::none:
    break;
  default:
    return codec::encode_result::fail({ errc::invalid_argument, field::method });
  }
  encode_statistics stats{};
  codec::encode_output output{ sink, limit, stats.output_bytes_ };
  std::array<std::byte, codec::step_slice> page{};
  while (!stop.stop_requested()) {
    auto const read = source(page);
    if (read.failed_) { return codec::encode_result::fail({ errc::io_error, field::input }); }
    if (stop.stop_requested()) { break; }
    auto const sent = output.write(std::span(page).first(read.count_));
    if (auto const *error = sent.error_if()) { return codec::encode_result::fail(*error); }
    if (read.final_) {
      stats.status_ = encode_status::complete;
      break;
    }
  }
  return codec::encode_result::success(stats);
}
}// namespace dacoexec::detail::tar

namespace dacoexec::tar {
//! next() supplies each file. Pull exactly the announced bytes through operator(), including EOF.
template<file_source Source, encode_sink Sink>
// NOLINTNEXTLINE(cppcoreguidelines-missing-std-forward) Borrow callbacks as lvalues.
[[nodiscard]] auto encode(Source &&source, Sink &&sink, encode_options options = {}, std::stop_token const &stop = {})
  -> result<encode_statistics>
{
  detail::tar::stream input{ source, options, stop };
  // Both layers observe the same stop state even if a callback rebinds the caller's token.
  auto result = detail::tar::write_stream(input, sink, options, input.stop_token());
  if (input.error_) { return detail::codec::encode_result::fail(*input.error_); }
  if (!result.has_value()) { return result; }
  auto stats = *result.value_if();
  stats.input_bytes_ = input.consumed_;
  stats.members_ = input.members_;
  return detail::codec::encode_result::success(stats);
}
}// namespace dacoexec::tar
#endif
