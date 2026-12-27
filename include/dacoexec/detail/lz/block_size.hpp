//! Default raw block budget shared by the LZ readers and writers.
#ifndef DACOEXEC_DETAIL_LZ_BLOCK_SIZE_HPP
#define DACOEXEC_DETAIL_LZ_BLOCK_SIZE_HPP
#include <cstddef>

namespace dacoexec::detail::lz {
inline constexpr std::size_t default_block_size = 16U << 20U;
}// namespace dacoexec::detail::lz

namespace dacoexec::lz4 {
inline constexpr std::size_t default_block_size = detail::lz::default_block_size;
}// namespace dacoexec::lz4

namespace dacoexec::lzf {
inline constexpr std::size_t default_block_size = detail::lz::default_block_size;
}// namespace dacoexec::lzf

namespace dacoexec::snappy {
inline constexpr std::size_t default_block_size = detail::lz::default_block_size;
}// namespace dacoexec::snappy
#endif
