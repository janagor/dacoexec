#include <array>
#include <cstddef>
#include <cstdint>
#include <dacoexec/packing.hpp>
#include <span>
#include <vector>

[[nodiscard]] auto installed_packing_round_trip() -> bool
{
  namespace packing = dacoexec::packing;
  std::vector<std::uint64_t> const words{ 1, 2, 3 };
  std::vector<std::uint64_t> restored(words.size());
  constexpr std::size_t capacity = 64;
  std::array<std::byte, capacity> bytes{};
  auto const fixed = packing::pack(words, 2, bytes);
  if (!fixed.has_value()
      || !packing::unpack(std::span(bytes).first(*fixed.value_if()), 2, words.size(), restored).has_value()
      || restored != words) {
    return false;
  }
  auto const frames = packing::encode_for(words, bytes);
  if (!frames.has_value()
      || !packing::decode_for(std::span(bytes).first(*frames.value_if()), words.size(), restored).has_value()
      || restored != words) {
    return false;
  }
  auto const simple = packing::encode_simple8b(words, bytes);
  return simple.has_value()
         && packing::decode_simple8b(std::span(bytes).first(*simple.value_if()), words.size(), restored).has_value()
         && restored == words;
}
