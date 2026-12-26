#include "../test/support/xz_schedules.hpp"
#include "encode_schedules.hpp"
#include <dacoexec/xz.hpp>

extern "C" auto LLVMFuzzerTestOneInput(unsigned char const *data, std::size_t size) -> int
{
  using namespace dacoexec;
  if (size > test::encode_input_limit) { return 0; }
  auto const input = std::as_bytes(std::span(data, size));
  constexpr unsigned dictionary = 4096;
  xz::limits limits{
    .max_output_bytes_ = test::encode_input_limit, .max_records_ = 32, .max_dictionary_bytes_ = dictionary
  };
  auto scratch = test::replay_storage(xz::decoder::workspace_size(limits));
  std::array<std::byte, test::encode_input_limit> output{};
  {
    xz::encode_options options{ .block_size_ = test::encode_split,
      .chunk_size_ = 127,
      .properties_ = { .dictionary_size_ = dictionary },
      .reset_ = static_cast<lzma2::reset_policy>(size % 3) };
    options.properties_.lc_ = static_cast<unsigned>(size % 5);
    options.properties_.lp_ = 4 - options.properties_.lc_;
    options.properties_.pb_ = static_cast<unsigned>((size / 5) % 5);
    constexpr std::array branches{ xz::bcj::none, xz::bcj::arm, xz::bcj::powerpc };
    constexpr std::array checks{ xz::check::crc64, xz::check::crc32, xz::check::none };
    options.filters_.branch_ = branches.at((size / 3) % 3);
    options.filters_.delta_distance_ = static_cast<unsigned>(size % 257);
    options.check_ = checks.at((size / 9) % 3);
    auto const wire = test::encode_schedules(input, options);
    xz::decoder decoder;
    if (!decoder.reset(limits, scratch).has_value()) { std::abort(); }
    auto const status = decoder.step(wire, true, output, 65536);
    auto const progress = decoder.progress();
    if (!status.has_value() || !progress.complete_ || progress.input_bytes_ != wire.size()
        || progress.delivered_bytes_ != size
        || progress.verified_bytes_ != (options.check_ == xz::check::none ? 0 : size)
        || !std::ranges::equal(input, std::span(output).first(size))) {
      std::abort();
    }
  }
  return 0;
}
