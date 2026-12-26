#include "../test/support/lzma2_schedules.hpp"
#include "encode_schedules.hpp"
#include <dacoexec/lzma2.hpp>

extern "C" auto LLVMFuzzerTestOneInput(unsigned char const *data, std::size_t size) -> int
{
  using namespace dacoexec;
  if (size > test::encode_input_limit) { return 0; }
  auto const input = std::as_bytes(std::span(data, size));
  constexpr unsigned dictionary = 4096;
  lzma2::limits limits{ .max_output_bytes_ = test::encode_input_limit, .dictionary_size_ = dictionary };
  auto scratch = test::replay_storage(lzma2::decoder::workspace_size(limits));
  std::array<std::byte, test::encode_input_limit> output{};
  {
    lzma2::encode_options options{ .block_size_ = test::encode_split,
      .properties_ = { .dictionary_size_ = dictionary },
      .reset_ = static_cast<lzma2::reset_policy>(size % 3) };
    options.properties_.lc_ = static_cast<unsigned>(size % 5);
    options.properties_.lp_ = 4 - options.properties_.lc_;
    options.properties_.pb_ = static_cast<unsigned>((size / 5) % 5);
    auto const wire = test::encode_schedules(input, options);
    lzma2::decoder decoder;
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
