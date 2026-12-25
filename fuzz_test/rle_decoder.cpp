#include "error_policy.hpp"
#include <array>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <dacoexec/rle_decoder.hpp>
#include <span>

extern "C" auto LLVMFuzzerTestOneInput(std::uint8_t const *data, std::size_t size) -> int
{
  constexpr std::size_t limit = 64U << 10U;
  if (size > limit) { return 0; }
  auto const bytes = std::as_bytes(std::span(data, size));
  std::array<std::byte, limit> scratch{};
  std::array<std::byte, limit> output{};
  dacoexec::rle::decoder decoder;
  if (!decoder.reset({ limit, limit }, scratch).has_value()) { std::abort(); }
  auto const status = decoder.step(bytes, true, output, 4 * limit);
  if (auto const *error = status.error_if()) {
    if (!dacoexec::fuzz::expected_archive_error(error->code_)) { std::abort(); }
  } else if (*status.value_if() != dacoexec::step_status::done) {
    std::abort();
  }
  return 0;
}
