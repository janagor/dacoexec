//! Fixed byte alphabet shared by checked and range-based probability models.
#ifndef DACOEXEC_MODEL_ALPHABET_HPP
#define DACOEXEC_MODEL_ALPHABET_HPP
#include <array>
#include <cstddef>
#include <cstdint>

namespace dacoexec::detail::model {
/**
 * Number of distinct byte values. Index 0 is the byte 0x00 and index 255 is 0xFF.
 */
inline constexpr std::size_t alphabet_size = 256;

/**
 * Occurrence count of every byte value. A zero entry means that symbol is absent.
 */
using frequency_table = std::array<std::uint64_t, alphabet_size>;

}// namespace dacoexec::detail::model
#endif
