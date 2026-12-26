#include <cstddef>
#include <dacoexec/mtf.hpp>
#include <vector>

[[nodiscard]] auto installed_mtf_round_trip() -> bool
{
  using std::byte;
  std::vector<byte> const input{ byte{ 2 }, byte{ 2 }, byte{ 1 }, byte{ 2 } };
  std::vector<byte> const ranks{ byte{ 2 }, byte{ 0 }, byte{ 2 }, byte{ 1 } };
  std::vector<byte> restored(input.size());
  return dacoexec::mtf::encode(input, restored).has_value() && restored == ranks
         && dacoexec::mtf::decode(ranks, restored).has_value() && restored == input;
}
