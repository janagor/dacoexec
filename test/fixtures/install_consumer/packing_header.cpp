#include <cstdint>
#include <dacoexec/packing.hpp>
#include <vector>

[[nodiscard]] auto installed_packing_round_trip() -> bool
{
  namespace packing = dacoexec::packing;
  std::vector<std::uint64_t> const words{ 1, 2, 3 };
  std::vector<std::uint64_t> restored(words.size());
  return packing::unpack(packing::pack(words, 2), 2, words.size(), restored).has_value() && restored == words
         && packing::decode_for(packing::encode_for(words), words.size(), restored).has_value() && restored == words
         && packing::decode_simple8b(packing::encode_simple8b(words), words.size(), restored).has_value()
         && restored == words;
}
