#include <cstddef>
#include <dacoexec/bwt.hpp>
#include <vector>

[[nodiscard]] auto installed_bwt_round_trip() -> bool
{
  using std::byte;
  std::vector<byte> const input{ byte{ 2 }, byte{ 1 }, byte{ 2 }, byte{ 1 } };
  std::vector<byte> const column{ byte{ 2 }, byte{ 2 }, byte{ 1 }, byte{ 1 } };
  dacoexec::bwt::block const block = dacoexec::bwt::transform(input);
  std::vector<byte> restored(input.size());
  std::vector<byte> scratch(dacoexec::bwt::workspace_size(input.size()));
  return block.last_column_ == column && block.primary_index_ == 2
         && dacoexec::bwt::inverse(block.last_column_, block.primary_index_, restored, scratch).has_value()
         && restored == input;
}
