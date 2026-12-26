#ifndef DACOEXEC_TEST_LZ_CASES_HPP
#define DACOEXEC_TEST_LZ_CASES_HPP
#include "../../src/decoder_driver.hpp"
#include "archive_schedules.hpp"
#include "stream_cases.hpp"
#include <cstddef>
#include <dacoexec/decoder.hpp>
#include <dacoexec/detail/facade_sink.hpp>
#include <dacoexec/result.hpp>
#include <iterator>
#include <limits>
#include <stdexcept>
#include <utility>
#include <vector>

namespace dacoexec::test {
template<class Decoder>
auto read_lz(auto &&wire, auto &&sink, typename Decoder::limits_type limits = {}) -> result<stream_counts>
{
  Decoder decoder;
  auto const bound = Decoder::workspace_size(limits);
  auto const workspace =
    replay_storage(bound > static_cast<std::size_t>(std::numeric_limits<std::ptrdiff_t>::max()) ? 0 : bound);
  auto const status = decoder.reset(limits, workspace);
  if (!status.has_value()) { return result<stream_counts>::fail(*status.error_if()); }
  client::range_reader pages(wire);
  auto const step = detail::with_byte_sink(std::forward<decltype(sink)>(sink),
    [&](auto &target) -> result<step_status> { return client::drive(decoder, pages, target); });
  if (auto const *error = step.error_if()) { return result<stream_counts>::fail(*error); }
  auto const progress = decoder.progress();
  if (!progress.complete_) { throw std::logic_error("Unexpected cancellation"); }
  return result<stream_counts>::success(
    { progress.input_bytes_, progress.delivered_bytes_, progress.blocks_, progress.members_ });
}

template<class Decoder> auto valid_lz(auto &&wire, typename Decoder::limits_type limits = {}) -> std::vector<std::byte>
{
  std::vector<std::byte> output;
  if (!read_lz<Decoder>(wire, std::back_inserter(output), limits).has_value()) {
    throw std::logic_error("Expected a complete LZ stream");
  }
  return output;
}

template<class Decoder> auto lz_error(auto &&wire, typename Decoder::limits_type limits = {}) -> errc
{
  std::vector<std::byte> output;
  auto const status = read_lz<Decoder>(wire, std::back_inserter(output), limits);
  if (auto const *error = status.error_if()) { return error->code_; }
  throw std::logic_error("Expected a rejected LZ stream");
}
}// namespace dacoexec::test
#endif
