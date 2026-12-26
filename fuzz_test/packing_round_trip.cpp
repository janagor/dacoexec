#include <array>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <dacoexec/packing.hpp>
#include <span>
#include <vector>

// NOLINTNEXTLINE(readability-identifier-naming) Entry point required by libFuzzer.
extern "C" auto LLVMFuzzerTestOneInput(std::uint8_t const *data, std::size_t size) -> int
{
  namespace packing = dacoexec::packing;
  constexpr std::size_t limit = 4096;
  constexpr std::size_t max_count = limit / sizeof(std::uint64_t);
  constexpr unsigned bits = 8;
  constexpr unsigned widths = 65;
  constexpr unsigned payload_bits = 60;
  if (size == 0 || size > limit) { return 0; }
  std::span input(data, size);
  auto const width = input.front() % widths;
  input = input.subspan(1);
  std::vector<std::uint64_t> values;
  values.reserve(max_count);
  while (values.size() < max_count && !input.empty()) {
    std::uint64_t value = 0;
    for (unsigned i = 0; i < sizeof(value) && !input.empty(); ++i) {
      value = (value << bits) | input.front();
      input = input.subspan(1);
    }
    values.push_back(value);
  }
  constexpr packing::decode_options options{ .max_input_bytes_ = 2 * limit, .max_words_ = max_count };
  std::array<std::byte, 2 * limit> buffer{};
  std::vector<std::uint64_t> output(values.size());
  auto const encode_for = packing::encode_for(values, buffer);
  if (!encode_for.has_value()
      || !packing::decode_for(std::span(buffer).first(*encode_for.value_if()), values.size(), output, options)
        .has_value()
      || output != values) {
    std::abort();
  }
  if (width < widths - 1) {
    for (auto &value : values) { value &= (std::uint64_t{ 1 } << width) - 1; }
  }
  auto const pack = packing::pack(values, width, buffer);
  if (!pack.has_value()
      || !packing::unpack(std::span(buffer).first(*pack.value_if()), width, values.size(), output, options).has_value()
      || output != values) {
    std::abort();
  }
  for (auto &value : values) { value &= (std::uint64_t{ 1 } << payload_bits) - 1; }
  auto const encode_simple8b = packing::encode_simple8b(values, buffer);
  if (!encode_simple8b.has_value()
      || !packing::decode_simple8b(std::span(buffer).first(*encode_simple8b.value_if()), values.size(), output, options)
        .has_value()
      || output != values) {
    std::abort();
  }
  return 0;
}
