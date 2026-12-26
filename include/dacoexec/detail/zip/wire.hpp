//! ZIP record constants and checked ZIP64 expansion.
#ifndef DACOEXEC_DETAIL_ZIP_WIRE_HPP
#define DACOEXEC_DETAIL_ZIP_WIRE_HPP
#include <cstddef>
#include <cstdint>
#include <dacoexec/archive.hpp>
#include <dacoexec/detail/support/endian.hpp>
#include <dacoexec/detail/support/range.hpp>
#include <limits>
#include <span>

namespace dacoexec::zip {
// Keep all 16 wire bits so an unknown method cannot alias Store or Deflate.
// NOLINTNEXTLINE(performance-enum-size)
enum class method : std::uint16_t { store = 0, deflate = 8 };

struct limits
{
  static constexpr std::uint64_t default_entry_limit = 1'000'000;
  static constexpr std::uint64_t default_metadata_limit = 64U << 20U;
  std::uint64_t max_input_bytes_ = std::numeric_limits<std::uint64_t>::max();
  std::uint64_t max_output_bytes_ = std::numeric_limits<std::uint64_t>::max();
  std::uint64_t max_entries_ = default_entry_limit;
  std::uint64_t max_metadata_bytes_ = default_metadata_limit;
};

//! name_ remains valid until the next index operation. decoder::reset copies it.
struct entry
{
  archive::entry info_{};
  std::uint64_t local_offset_{};
  std::uint64_t directory_offset_{};
  std::uint64_t directory_end_{};
  std::uint64_t archive_size_{};
  std::uint64_t member_count_{};
  std::uint32_t crc_{};
  std::uint16_t flags_{};
  method method_{};
  bool wide_sizes_{};
};
}// namespace dacoexec::zip

namespace dacoexec::detail::zip {
using bytes = std::span<std::byte const>;
using support::at_byte;
using support::contains_range;
inline constexpr std::uint32_t end_signature = 0x06054B50U;
inline constexpr std::uint32_t locator_signature = 0x07064B50U;
inline constexpr std::uint32_t wide_end_signature = 0x06064B50U;
inline constexpr std::uint32_t central_signature = 0x02014B50U;
inline constexpr std::uint32_t local_signature = 0x04034B50U;
inline constexpr std::uint32_t descriptor_signature = 0x08074B50U;
inline constexpr auto sentinel16 = std::numeric_limits<std::uint16_t>::max();
inline constexpr auto sentinel32 = std::numeric_limits<std::uint32_t>::max();
inline constexpr std::size_t end_size = 22;
inline constexpr std::size_t locator_size = 20;
inline constexpr std::size_t wide_end_size = 56;
inline constexpr std::size_t central_size = 46;
inline constexpr std::size_t local_size = 30;
inline constexpr std::uint16_t descriptor_flag = 8;

// APPNOTE 4.3.7 through 4.3.16, byte offsets relative to the record start.
inline constexpr std::size_t wide_central_extra = 28;
inline constexpr std::size_t wide_local_extra = 20;
inline constexpr std::size_t descriptor_bytes = 16;
inline constexpr std::size_t wide_descriptor_bytes = 24;
inline constexpr std::uint16_t version_20 = 20;
inline constexpr std::uint16_t version_45 = 45;
inline constexpr std::uint16_t dos_epoch = 33;
inline constexpr std::uint32_t directory_bit = 16;
inline constexpr std::uint32_t regular_mode = 8;
inline constexpr std::size_t variable_fields_size = std::size_t{ 2 } * sentinel16;

namespace central_at {
  inline constexpr std::size_t version = 4;
  inline constexpr std::size_t common = 6;
  inline constexpr std::size_t flags = 8;
  inline constexpr std::size_t method = 10;
  inline constexpr std::size_t modified = 12;
  inline constexpr std::size_t crc = 16;
  inline constexpr std::size_t packed = 20;
  inline constexpr std::size_t plain = 24;
  inline constexpr std::size_t name = 28;
  inline constexpr std::size_t extra = 30;
  inline constexpr std::size_t comment = 32;
  inline constexpr std::size_t disk = 34;
  inline constexpr std::size_t attributes = 38;
  inline constexpr std::size_t local = 42;
}// namespace central_at

namespace local_at {
  inline constexpr std::size_t common = 4;
  inline constexpr std::size_t flags = 6;
  inline constexpr std::size_t method = 8;
  inline constexpr std::size_t crc = 14;
  inline constexpr std::size_t packed = 18;
  inline constexpr std::size_t plain = 22;
  inline constexpr std::size_t name = 26;
  inline constexpr std::size_t extra = 28;
}// namespace local_at

namespace common_at {
  inline constexpr std::size_t flags = 2;
  inline constexpr std::size_t method = 4;
  inline constexpr std::size_t date = 8;
  inline constexpr std::size_t crc = 10;
  inline constexpr std::size_t packed = 14;
  inline constexpr std::size_t plain = 18;
  inline constexpr std::size_t name = 22;
  inline constexpr std::size_t extra = 24;
}// namespace common_at

namespace end_at {
  inline constexpr std::size_t disks = 4;
  inline constexpr std::size_t disk_count = 8;
  inline constexpr std::size_t count = 10;
  inline constexpr std::size_t length = 12;
  inline constexpr std::size_t directory = 16;
  inline constexpr std::size_t comment = 20;
}// namespace end_at

namespace wide_at {
  inline constexpr std::size_t size = 4;
  inline constexpr std::size_t version_made = 12;
  inline constexpr std::size_t version_needed = 14;
  inline constexpr std::size_t disks = 16;
  inline constexpr std::size_t disk_count = 24;
  inline constexpr std::size_t count = 32;
  inline constexpr std::size_t length = 40;
  inline constexpr std::size_t directory = 48;
}// namespace wide_at

namespace locator_at {
  inline constexpr std::size_t disk = 4;
  inline constexpr std::size_t offset = 8;
  inline constexpr std::size_t disks = 16;
}// namespace locator_at

namespace extra_at {
  inline constexpr std::size_t plain = 4;
  inline constexpr std::size_t packed = 12;
  inline constexpr std::size_t offset = 20;
}// namespace extra_at

namespace descriptor_at {
  inline constexpr std::size_t crc = 4;
  inline constexpr std::size_t packed = 8;
  inline constexpr std::size_t plain = 12;
  inline constexpr std::size_t wide_plain = 16;
}// namespace descriptor_at

constexpr auto u16(bytes record, std::size_t offset) noexcept -> std::uint16_t
{ return support::read_u16_le(record.subspan(offset).first<2>()); }

constexpr auto u32(bytes record, std::size_t offset) noexcept -> std::uint32_t
{ return support::read_u32_le(record.subspan(offset).first<4>()); }

constexpr auto u64(bytes record, std::size_t offset) noexcept -> std::uint64_t
{ return support::read_le<std::uint64_t>(record.subspan(offset).first<sizeof(std::uint64_t)>()); }

struct sizes
{
  std::uint64_t plain_{};
  std::uint64_t packed_{};
  std::uint64_t offset_ = 0;
  std::uint32_t disk_ = 0;

  [[nodiscard]] auto wide() const noexcept -> bool { return plain_ == sentinel32 || packed_ == sentinel32; }

  // In the central directory ZIP64 values occur only for saturated fields,
  // in the fixed order plain, compressed, header offset, disk number.
  auto expand(bytes extra) noexcept -> bool
  {
    bool found = false;
    while (!extra.empty()) {
      if (extra.size() < 4) { return false; }
      auto const tag = u16(extra, 0);
      auto const len = u16(extra, 2);
      extra = extra.subspan(4);
      if (len > extra.size()) { return false; }
      auto data = extra.first(len);
      extra = extra.subspan(len);
      if (tag != 1) { continue; }
      if (found) { return false; }
      found = true;
      for (auto *value : { &plain_, &packed_, &offset_ }) {
        if (*value != sentinel32) { continue; }
        if (data.size() < sizeof(std::uint64_t)) { return false; }
        *value = u64(data, 0);
        data = data.subspan(sizeof(std::uint64_t));
      }
      if (disk_ == sentinel16) {
        if (data.size() < 4) { return false; }
        disk_ = u32(data, 0);
      }
    }
    return found || (!wide() && offset_ != sentinel32 && disk_ != sentinel16);
  }
};

constexpr auto supported(dacoexec::zip::method method, std::uint16_t flags) noexcept -> bool
{
  auto const compressed = method == dacoexec::zip::method::deflate;
  auto const allowed = compressed ? 0x080EU : 0x0808U;
  return (compressed || method == dacoexec::zip::method::store) && (flags & ~allowed) == 0;
}
}// namespace dacoexec::detail::zip
#endif
