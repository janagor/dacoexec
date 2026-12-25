//! Test and benchmark hosts for the strict DEFLATE family.
#ifndef DACOEXEC_TEST_STREAM_CASES_HPP
#define DACOEXEC_TEST_STREAM_CASES_HPP
#include "../../src/decoder_driver.hpp"
#include <cstddef>
#include <cstdint>
#include <dacoexec/deflate_decoder.hpp>
#include <dacoexec/detail/facade_sink.hpp>
#include <dacoexec/result.hpp>
#include <iterator>
#include <stdexcept>
#include <utility>
#include <vector>

namespace dacoexec::test {
struct stream_counts
{
  std::uint64_t input_bytes_;
  std::uint64_t output_bytes_;
  std::uint64_t blocks_;
  std::uint64_t members_;
};

template<class Decoder, class Source, class Destination>
// NOLINTNEXTLINE(cppcoreguidelines-missing-std-forward) The reader borrows the source for this call.
auto read_stream(Source &&source, Destination &&destination, deflate::limits limits = {}) -> result<stream_counts>
{
  using outcome = result<stream_counts>;
  Decoder decoder;
  auto const ready = decoder.reset(limits);
  if (auto const *error = ready.error_if()) { return outcome::fail(*error); }
  client::range_reader pages(source);
  auto const step = detail::with_byte_sink(
    std::forward<Destination>(destination), [&](auto &sink) -> auto { return client::drive(decoder, pages, sink); });
  if (auto const *error = step.error_if()) { return outcome::fail(*error); }
  auto const progress = decoder.progress();
  if (!progress.complete_) { throw std::logic_error("Unexpected cancellation"); }
  return outcome::success({ progress.input_bytes_, progress.delivered_bytes_, progress.blocks_, progress.members_ });
}

template<class Stats> auto checked_stats(Stats const &stats) -> Stats { return stats; }

template<class Stats> auto checked_stats(result<Stats> const &decoded) -> Stats
{
  if (auto const *stats = decoded.value_if()) { return *stats; }
  throw std::logic_error("Expected a valid fixture");
}

template<class Decoder> auto valid_stream(auto &&wire, deflate::limits limits = {}) -> std::vector<std::byte>
{
  std::vector<std::byte> output;
  static_cast<void>(checked_stats(read_stream<Decoder>(wire, std::back_inserter(output), limits)));
  return output;
}

template<class Decoder> auto stream_error(auto &&wire, deflate::limits limits = {}) -> errc
{
  std::vector<std::byte> output;
  auto const status = read_stream<Decoder>(wire, std::back_inserter(output), limits);
  if (auto const *error = status.error_if()) { return error->code_; }
  throw std::logic_error("Expected a rejected fixture");
}
}// namespace dacoexec::test
#endif
