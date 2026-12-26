//! Fixture adapters for strict, verified archive decoders.
#ifndef DACOEXEC_TEST_ARCHIVE_CASES_HPP
#define DACOEXEC_TEST_ARCHIVE_CASES_HPP
#include "../../src/decoder_driver.hpp"
#include "../../src/decoder_storage.hpp"
#include "stream_cases.hpp"
#include <cstddef>
#include <cstdint>
#include <dacoexec/detail/facade_sink.hpp>
#include <dacoexec/errc.hpp>
#include <dacoexec/result.hpp>
#include <iterator>
#include <span>
#include <stdexcept>
#include <vector>

namespace dacoexec::test {
struct archive_counts
{
  std::uint64_t input_bytes_;
  std::uint64_t output_bytes_;
  std::uint64_t frames_;
};

// Fixture hosts own the workspace and the sink. Bad input remains a result
// so negative tests can inspect the precise diagnostic.
template<class Decoder, class Archive, class Sink>
auto read_archive_with_scratch(Archive &wire,
  Sink &sink,
  typename Decoder::limits_type limits,
  std::span<std::byte> scratch) -> result<archive_counts>
{
  using outcome = result<archive_counts>;
  Decoder decoder;
  auto const reset = decoder.reset(limits, scratch);
  if (auto const *error = reset.error_if()) { return outcome::fail(*error); }
  client::range_reader pages(wire);
  auto const status =
    detail::with_byte_sink(sink, [&](auto &target) -> auto { return client::drive(decoder, pages, target); });
  if (auto const *error = status.error_if()) { return outcome::fail(*error); }
  auto const progress = decoder.progress();
  if (!progress.complete_) { throw std::logic_error("Unexpected cancellation"); }
  return outcome::success({ progress.input_bytes_, progress.delivered_bytes_, progress.frames_ });
}

template<class Decoder, class Archive, class Sink>
auto read_archive(Archive &wire, Sink &sink, typename Decoder::limits_type limits) -> result<archive_counts>
{
  client::decoder_storage storage;
  auto const scratch = storage.acquire(Decoder::workspace_size(limits.max_frame_size_));
  return read_archive_with_scratch<Decoder>(wire, sink, limits, scratch);
}

template<class Decoder>
auto read_plain(auto &wire, std::vector<std::byte> &output, typename Decoder::limits_type limits = {})
  -> result<archive_counts>
{
  auto sink = std::back_inserter(output);
  return read_archive<Decoder>(wire, sink, limits);
}

template<class Decoder>
auto valid_archive(auto &&wire, typename Decoder::limits_type limits = {}) -> std::vector<std::byte>
{
  std::vector<std::byte> output;
  auto sink = std::back_inserter(output);
  static_cast<void>(checked_stats(read_archive<Decoder>(wire, sink, limits)));
  return output;
}

template<class Decoder> auto archive_error(auto &&wire, typename Decoder::limits_type limits = {}) -> errc
{
  std::vector<std::byte> output;
  auto sink = std::back_inserter(output);
  auto const status = read_archive<Decoder>(wire, sink, limits);
  if (auto const *error = status.error_if()) { return error->code_; }
  throw std::logic_error("Expected a rejected archive");
}
}// namespace dacoexec::test
#endif
