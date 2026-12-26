#include "../test/support/lzma_schedules.hpp"
#include "encode_schedules.hpp"
#include <dacoexec/lzma.hpp>

extern "C" auto LLVMFuzzerTestOneInput(unsigned char const *data, std::size_t size) -> int
{
  using namespace dacoexec;
  if (size > test::encode_input_limit) { return 0; }
  auto const input = std::as_bytes(std::span(data, size));
  constexpr unsigned dictionary = 4096;
  lzma::limits limits{ .max_output_bytes_ = test::encode_input_limit, .max_dictionary_bytes_ = dictionary };
  auto scratch = test::replay_storage(lzma::decoder::workspace_size(limits));
  std::array<std::byte, test::encode_input_limit> output{};
  for (bool const raw : { false, true }) {
    lzma::encode_options options{ .block_size_ = raw ? test::encode_split : test::encode_input_limit,
      .properties_ = { .dictionary_size_ = dictionary },
      .raw_ = raw };
    if (raw) {
      options.size_ = size;
      options.end_marker_ = false;
      options.properties_.lc_ = static_cast<unsigned>(size % 5);
      options.properties_.lp_ = 4 - options.properties_.lc_;
      options.properties_.pb_ = static_cast<unsigned>((size / 5) % 5);
      limits.raw_ = lzma::raw_stream{ options.properties_, size };
      limits.marker_ = lzma::end_marker::forbidden;
    }
    auto const wire = test::encode_schedules(input, options);
    lzma::decoder decoder;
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
