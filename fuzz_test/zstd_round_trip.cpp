#include "../test/support/zstd_schedules.hpp"
#include "encode_schedules.hpp"
#include <dacoexec/zstd.hpp>

extern "C" auto LLVMFuzzerTestOneInput(unsigned char const *data, std::size_t size) -> int
{
  using namespace dacoexec;
  if (size > test::encode_input_limit) { return 0; }
  auto const input = std::as_bytes(std::span(data, size));
  constexpr zstd::limits limits{ .max_output_bytes_ = test::encode_input_limit,
    .max_window_bytes_ = detail::zstd::max_block };
  auto scratch = test::replay_storage(zstd::decoder::workspace_size(limits));
  std::array<std::byte, test::encode_input_limit> output{};
  for (bool const split : { false, true }) {
    zstd::encode_options options{ .block_size_ = split ? test::encode_split : test::encode_input_limit,
      .checksum_ = !split };
    auto const wire = test::encode_schedules(input, options);
    zstd::decoder decoder;
    if (!decoder.reset(limits, scratch).has_value()) { std::abort(); }
    auto const status = decoder.step(wire, true, output, 65536);
    auto const progress = decoder.progress();
    if (!status.has_value() || !progress.complete_ || progress.input_bytes_ != wire.size()
        || progress.delivered_bytes_ != size || progress.verified_bytes_ != (split ? 0 : size)
        || !std::ranges::equal(input, std::span(output).first(size))) {
      std::abort();
    }
  }
  return 0;
}
