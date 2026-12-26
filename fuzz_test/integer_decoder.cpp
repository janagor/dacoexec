#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <dacoexec/bit.hpp>
#include <dacoexec/errc.hpp>
#include <dacoexec/integer.hpp>
#include <initializer_list>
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
  auto const check = [&](auto decode) -> void {
    dacoexec::bit_reader reader;
    if (!reader.reset(payload, valid).has_value()) { std::abort(); }
    auto const status = decode(reader);
    if (status.has_value()) {
      if (reader.remaining_bits() >= valid) { std::abort(); }
      return;
    }
    auto const code = status.error_if()->code_;
    if (code != dacoexec::errc::truncated_input && code != dacoexec::errc::numeric_overflow
        && code != dacoexec::errc::invalid_payload && code != dacoexec::errc::codeword_limit_exceeded) {
      std::abort();
    }
  };
  for (auto decode :
    { codes::read_varint, codes::read_fibonacci, codes::read_omega, codes::read_delta, codes::read_gamma }) {
    check(decode);
  }
  check(codes::read_sleb128);
  check(codes::read_zigzag_uleb128);
  check([order](auto &reader) { return codes::read_exp_golomb(reader, order); });
  check([order](auto &reader) { return codes::read_golomb(reader, order + 1, { orders }); });
  check([order](auto &reader) { return codes::read_rice(reader, order, { orders }); });
  return 0;
}
