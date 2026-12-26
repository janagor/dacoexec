#include "../test/support/brotli_schedules.hpp"
#include "encode_schedules.hpp"
#include <dacoexec/brotli.hpp>

extern "C" auto LLVMFuzzerTestOneInput(unsigned char const *data, std::size_t size) -> int
{
  using namespace dacoexec;
  if (size > test::encode_input_limit) { return 0; }
  auto const input = std::as_bytes(std::span(data, size));
  auto const exponent = 10U + static_cast<unsigned>(size % 15);
  brotli::limits limits{ .max_output_bytes_ = test::encode_input_limit, .max_window_bits_ = exponent, .max_trees_ = 1 };
  auto scratch = test::replay_storage(brotli::decoder::workspace_size(limits));
  std::array<std::byte, test::encode_input_limit> output{};
  {
    brotli::encode_options options{
      .block_size_ = test::encode_split, .window_bits_ = exponent, .compressed_ = size % 4 != 3
    };
    auto const wire = test::encode_schedules(input, options);
    brotli::decoder decoder;
    if (!decoder.reset(limits, scratch).has_value()) { std::abort(); }
    auto const status = decoder.step(wire, true, output, 65536);
    auto const progress = decoder.progress();
    if (!status.has_value() || !progress.complete_ || progress.input_bytes_ != wire.size()
        || progress.delivered_bytes_ != size || progress.verified_bytes_ != 0
        || !std::ranges::equal(input, std::span(output).first(size))) {
      std::abort();
    }
  }
  return 0;
}
