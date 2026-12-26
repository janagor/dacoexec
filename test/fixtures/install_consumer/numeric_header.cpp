#include <cstddef>
#include <cstdint>
#include <dacoexec/numeric.hpp>
#include <span>
#include <vector>

[[nodiscard]] auto installed_numeric_round_trip() -> bool
{
  namespace numeric = dacoexec::numeric;
  std::vector<std::uint16_t> const words{ 1, 0, 3, 1, 0, 4, 0, 2 };
  auto const residuals = numeric::second_differences(std::span(words));
  auto const bytes = std::as_bytes(std::span(words));
  auto const planes = numeric::bit_shuffle(bytes, sizeof(std::uint16_t));
  std::vector<std::uint16_t> restored(words.size());
  std::vector<std::byte> output(bytes.size());
  return numeric::inverse_second_differences(std::span(residuals), restored).has_value() && restored == words
         && numeric::bit_unshuffle(planes, sizeof(std::uint16_t), output).has_value()
         && output == std::vector(bytes.begin(), bytes.end());
}
