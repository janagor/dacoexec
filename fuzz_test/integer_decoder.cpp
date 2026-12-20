#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <dacoexec/bit.hpp>
#include <dacoexec/error.hpp>
#include <dacoexec/integer.hpp>
#include <functional>
#include <span>

// NOLINTNEXTLINE(readability-identifier-naming) Entry point required by libFuzzer.
extern "C" auto LLVMFuzzerTestOneInput(std::uint8_t const *data, std::size_t size) -> int
{
  namespace codes = dacoexec::integer;
  constexpr std::size_t limit = 64U << 10U;
  constexpr unsigned orders = 64;
  constexpr unsigned bits = 8;
  if (size == 0 || size > limit) { return 0; }
  std::span const input(data, size);
  auto const order = input.front() % orders;
  auto const payload = std::as_bytes(input.subspan(1));
  auto const valid = (payload.size() * bits) - (payload.empty() ? 0U : input.back() % bits);
  auto const check = [&](auto decode, bool leb = false) -> void {
    dacoexec::bit_reader reader(payload, valid);
    try {
      (void)std::invoke(decode, std::ref(reader));
      if (reader.remaining_bits() >= valid) { std::abort(); }
    } catch (dacoexec::exception const &error) {
      if (error.code() != dacoexec::errc::truncated_input && error.code() != dacoexec::errc::numeric_overflow
          && !(leb && error.code() == dacoexec::errc::invalid_payload)) {
        throw;
      }
    }
  };
  check(codes::read_varint, true);
  check(codes::read_sleb128, true);
  check(codes::read_zigzag_uleb128, true);
  check(codes::read_fibonacci);
  check(codes::read_omega);
  check([order](dacoexec::bit_reader &reader) -> std::uint64_t { return codes::read_exp_golomb(reader, order); });
  return 0;
}
