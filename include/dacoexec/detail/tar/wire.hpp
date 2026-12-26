//! POSIX ustar field positions and numeric conventions.
#ifndef DACOEXEC_DETAIL_TAR_WIRE_HPP
#define DACOEXEC_DETAIL_TAR_WIRE_HPP
#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <dacoexec/archive.hpp>
#include <dacoexec/decoder.hpp>
#include <dacoexec/detail/support/byte.hpp>
#include <limits>
#include <optional>
#include <span>
#include <string_view>

namespace dacoexec::tar {
enum class status : std::uint8_t { entry, need_input, need_output, yielded, done, cancelled };

struct limits
{
  std::uint64_t max_input_bytes_ = std::numeric_limits<std::uint64_t>::max();
  std::uint64_t max_output_bytes_ = std::numeric_limits<std::uint64_t>::max();
  std::uint64_t max_archive_bytes_ = std::numeric_limits<std::uint64_t>::max();
  std::uint64_t max_entry_bytes_ = std::numeric_limits<std::uint64_t>::max();
  std::uint64_t max_entries_ = 1'000'000;
  std::uint64_t max_metadata_bytes_ = 64ULL << 20U;
  std::size_t max_name_bytes_ = 4096;
  std::size_t max_pax_record_bytes_ = 8192;
};
}// namespace dacoexec::tar

namespace dacoexec::detail::tar {
using dacoexec::tar::limits;
using dacoexec::tar::status;
using outcome = result<status>;
inline constexpr std::size_t block_size = 512;
using block = std::array<char, block_size>;
inline constexpr std::string_view magic{ "ustar\00000", 8 };
inline constexpr std::size_t mode = 100;
inline constexpr std::size_t uid = 108;
inline constexpr std::size_t gid = 116;
inline constexpr std::size_t size_at = 124;
inline constexpr std::size_t time_at = 136;
inline constexpr std::size_t checksum_at = 148;
inline constexpr std::size_t type_at = 156;
inline constexpr std::size_t magic_at = 257;
inline constexpr std::size_t major_at = 329;
inline constexpr std::size_t minor_at = 337;
inline constexpr std::size_t prefix_at = 345;
inline constexpr std::size_t prefix_size = 155;
inline constexpr unsigned octal_base = 8;
inline constexpr std::size_t numeric_size = 12;
inline constexpr std::uint64_t octal_max = 077777777777ULL;

constexpr auto padding(std::uint64_t size) noexcept -> std::size_t
{ return (block_size - static_cast<unsigned>(size % block_size)) % block_size; }

constexpr auto checksum(block const &header) noexcept -> std::uint32_t
{
  std::uint32_t sum{};
  for (std::size_t i = 0; i != header.size(); ++i) {
    sum += i >= checksum_at && i < type_at ? static_cast<unsigned>(' ') : static_cast<unsigned char>(header.at(i));
  }
  return sum;
}

constexpr auto octal(std::string_view digits, bool optional = false) noexcept -> std::optional<std::uint64_t>
{
  std::uint64_t value{};
  bool found = false;
  bool ended = false;
  for (char const digit : digits) {
    if (digit == '\0' || digit == ' ') {
      ended = ended || found || digit == '\0';
    } else if (!ended && digit >= '0' && digit <= '7') {
      found = true;
      value = (value * octal_base) + static_cast<unsigned>(digit - '0');
    } else {
      return {};
    }
  }
  // Blank device numbers are common on regular files. Every nonempty
  // octal field must finish with at least one space or NUL.
  if (found ? !ended : !optional) { return {}; }
  return value;
}

struct header_info
{
  std::uint64_t size_;
  std::uint64_t time_;
  char type_;
};

inline auto parse_header(block const &header, std::uint64_t base) noexcept -> result<header_info>
{
  using parsed = result<header_info>;
  std::string_view const raw(header.data(), header.size());
  auto const position = [base](
                          std::size_t offset) -> std::uint64_t { return base + (offset * support::bits_per_byte); };
  auto const sum = octal(raw.substr(checksum_at, 8));
  if (!sum) { return parsed::fail({ errc::invalid_archive, field::header_checksum, position(checksum_at) }); }
  if (*sum != checksum(header)) {
    return parsed::fail({ errc::checksum_mismatch, field::header_checksum, position(checksum_at) });
  }
  if (raw.substr(magic_at, magic.size()) != magic) {
    return parsed::fail({ errc::unsupported_coder, field::signature, position(magic_at) });
  }
  auto const type = header.at(type_at);
  if (type != '0' && type != '\0' && type != '5' && type != 'g' && type != 'x') {
    return parsed::fail({ errc::unsupported_coder, field::method, position(type_at) });
  }
  header_info info{ .size_ = 0, .time_ = 0, .type_ = type };
  for (auto const offset : { mode, uid, gid, major_at, minor_at, size_at, time_at }) {
    auto const digits = raw.substr(offset, offset == size_at || offset == time_at ? numeric_size : 8);
    auto const number = octal(digits, offset >= major_at);
    if (!number) {
      auto const code =
        static_cast<unsigned char>(digits.front()) >= 128 ? errc::unsupported_coder : errc::invalid_archive;
      return parsed::fail({ code, offset == size_at ? field::member_size : field::integer, position(offset) });
    }
    if (offset == size_at) { info.size_ = *number; }
    if (offset == time_at) { info.time_ = *number; }
  }
  if (header.front() == '\0') { return parsed::fail({ errc::invalid_archive, field::name, base }); }
  return parsed::success(info);
}
}// namespace dacoexec::detail::tar
#endif
