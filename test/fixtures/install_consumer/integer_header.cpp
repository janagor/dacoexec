#include <array>
#include <cstddef>
#include <dacoexec/bit.hpp>
#include <dacoexec/integer.hpp>

[[nodiscard]] auto installed_integer_round_trip() -> bool
{
  std::array<std::byte, 1> data{};
  dacoexec::bit_writer out(data.begin());
  if (!dacoexec::integer::write_exp_golomb(out, 2, 1).has_value()) { return false; }
  auto const end = out.finish();
  if (!end.has_value()) { return false; }
  auto const padding = *end.value_if();
  constexpr unsigned bits = 8;
  dacoexec::bit_reader reader;
  if (!reader.reset(data, bits - padding).has_value()) { return false; }
  auto const number = dacoexec::integer::read_exp_golomb(reader, 1);
  return number.has_value() && *number.value_if() == 2 && reader.remaining_bits() == 0;
}
