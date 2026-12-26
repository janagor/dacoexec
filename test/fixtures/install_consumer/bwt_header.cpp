#include <cstddef>
#include <dacoexec/bwt.hpp>
#include <vector>

[[nodiscard]] auto installed_bwt_round_trip() -> bool
{
  using std::byte;
  std::vector<byte> const input{ byte{ 2 }, byte{ 1 }, byte{ 2 }, byte{ 1 } };
  std::vector<byte> const column{ byte{ 2 }, byte{ 2 }, byte{ 1 }, byte{ 1 } };
  std::vector<byte> actual(input.size());
  auto const row = dacoexec::bwt::transform(input, actual);
  std::vector<byte> restored(input.size());
  std::vector<byte> scratch(dacoexec::bwt::workspace_size(input.size()));
  return actual == column && row.value_if() != nullptr && *row.value_if() == 2
         && dacoexec::bwt::inverse(actual, *row.value_if(), restored, scratch).has_value() && restored == input;
}
