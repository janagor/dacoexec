#ifndef DACOEXEC_TEST_ARCHIVE_CONTRACT_HPP
#define DACOEXEC_TEST_ARCHIVE_CONTRACT_HPP

#include <cstddef>
#include <span>
#include <vector>

namespace dacoexec::test::archive {
using bytes = std::vector<std::byte>;
constexpr std::size_t archive_header = 8;
constexpr std::size_t frame_header = 13;
constexpr std::size_t crc_offset = 9;
constexpr std::size_t default_block = 1U << 20U;
constexpr std::size_t max_block = 16U << 20U;

// Complete archives keep codec-specific tags and metadata in the fixtures.
// RAW contains one byte. compressed_ contains one frame encoding plain_.
struct known_archives
{
  bytes empty_;
  bytes raw_;
  bytes compressed_;
  bytes plain_;
};

struct span_sink
{
  bytes data_;

  void write(std::span<std::byte const> chunk) { data_.insert(data_.end(), chunk.begin(), chunk.end()); }
};
}// namespace dacoexec::test::archive
#endif
