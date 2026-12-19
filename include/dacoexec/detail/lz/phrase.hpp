//! Iterative parent-chain expansion shared by LZ78 and LZW.
#ifndef DACOEXEC_LZ_PHRASE_HPP
#define DACOEXEC_LZ_PHRASE_HPP

#include <cstddef>
#include <cstdint>
#include <vector>

namespace dacoexec::detail::lz {
struct phrase
{
  std::uint16_t parent_{};
  std::uint16_t length_{};
  std::byte suffix_{};
};

// The caller checks the full expansion (including any extra suffix) against
// the remaining frame size. Each stored parent shortens the phrase by one.
inline auto append_phrase(std::vector<phrase> const &phrases, std::uint16_t index, std::vector<std::byte> &output)
  -> void
{
  auto const begin = output.size();
  output.resize(begin + phrases.at(index).length_);
  for (auto end = output.size(); end != begin; index = phrases.at(index).parent_) {
    output.at(--end) = phrases.at(index).suffix_;
  }
}
}// namespace dacoexec::detail::lz
#endif// DACOEXEC_LZ_PHRASE_HPP
