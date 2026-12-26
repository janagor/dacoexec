#include <array>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <dacoexec/errc.hpp>
#include <dacoexec/packing.hpp>
#include <span>

// NOLINTNEXTLINE(readability-identifier-naming) Entry point required by libFuzzer.
extern "C" auto LLVMFuzzerTestOneInput(std::uint8_t const *data, std::size_t size) -> int
{
  namespace packing = dacoexec::packing;
  using dacoexec::errc;
  constexpr std::size_t limit = 64U << 10U;
  constexpr std::size_t prefix = 3;
  constexpr unsigned byte_bits = 8;
  constexpr packing::decode_options options{ .max_input_bytes_ = limit, .max_words_ = limit / sizeof(std::uint64_t) };
  if (size < prefix || size > limit) { return 0; }
  std::span const input(data, size);
  auto const width = input.front();
  auto const count = input.subspan(1).front() + (std::size_t{ input.first(prefix).back() } << byte_bits);
  auto const block = std::as_bytes(input.subspan(prefix));
  std::array<std::uint64_t, options.max_words_> output{};
  auto const valid = [count](dacoexec::result<void> status, errc extra) -> bool {
    if (status.has_value()) { return count <= options.max_words_; }
    auto const code = status.error_if()->code_;
    return code == errc::invalid_payload || code == errc::truncated_input || code == errc::output_limit_exceeded
           || code == extra;
  };
  if (!valid(packing::unpack(block, width, count, output, options), errc::invalid_argument)
      || !valid(packing::decode_for(block, count, output, options), errc::numeric_overflow)
      || !valid(packing::decode_simple8b(block, count, output, options), errc::invalid_payload)) {
    std::abort();
  }
  return 0;
}
