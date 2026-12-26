#include "../test/support/archive_schedules.hpp"
#include "encode_schedules.hpp"
#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdlib>
#include <dacoexec/flac.hpp>
#include <span>

// NOLINTNEXTLINE(readability-identifier-naming) libFuzzer entry point.
extern "C" auto LLVMFuzzerTestOneInput(unsigned char const *data, std::size_t size) -> int
{
  namespace test = dacoexec::test;
  namespace flac = dacoexec::flac;
  if (size > test::encode_input_limit) { return 0; }
  auto const input = std::as_bytes(std::span(data, size));
  unsigned const channels = size % 8 == 0 ? 2 : 1;
  auto const depth = [=]() -> unsigned {
    constexpr unsigned octet = 8;
    if (size % 4 == 0) { return (4 * octet) / channels; }
    if (size % 3 == 0) { return 3 * octet; }
    return size % 2 == 0 ? 2 * octet : octet;
  }();
  flac::limits const limits{
    .max_output_bytes_ = test::encode_input_limit, .max_block_size_ = test::encode_split, .max_channels_ = channels
  };
  auto scratch = test::replay_storage(flac::decoder::workspace_size(limits));
  std::array<std::byte, test::encode_input_limit> output{};
  {
    flac::encode_options const options{ .block_size_ = test::encode_split,
      .format_ = { .channels_ = channels, .bits_per_sample_ = depth } };
    auto const wire = test::encode_schedules(input, options);
    flac::decoder decoder;
    if (!decoder.reset(limits, scratch).has_value()) { std::abort(); }
    auto const status = decoder.step(wire, true, output, 65536);
    auto const progress = decoder.progress();
    if (!status.has_value() || !progress.complete_ || progress.input_bytes_ != wire.size()
        || progress.delivered_bytes_ != size || progress.verified_bytes_ != size
        || !std::ranges::equal(input, std::span(output).first(size))) {
      std::abort();
    }
  }
  return 0;
}
