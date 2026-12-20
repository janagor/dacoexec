#include <array>
#include <cstddef>
#include <dacoexec/bit.hpp>
#include <dacoexec/integer.hpp>

[[nodiscard]] auto installed_integer_round_trip() -> bool
{
  std::array<std::byte, 1> data{};
  dacoexec::bit_writer out(data.begin());
  dacoexec::integer::write_exp_golomb(out, 2, 1);
  auto const padding = out.finish();
  constexpr unsigned bits = 8;
  dacoexec::bit_reader reader(data, bits - padding);
  return dacoexec::integer::read_exp_golomb(reader, 1) == 2 && reader.remaining_bits() == 0;
}
