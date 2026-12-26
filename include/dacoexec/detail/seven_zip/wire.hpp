//! 7z constants, bounded headers, stream descriptors and checked wire integers.
#ifndef DACOEXEC_DETAIL_SEVEN_ZIP_WIRE_HPP
#define DACOEXEC_DETAIL_SEVEN_ZIP_WIRE_HPP
#include <dacoexec/archive.hpp>
#include <dacoexec/detail/support/crc32.hpp>
#include <dacoexec/detail/support/range.hpp>
#include <dacoexec/detail/xz/filters.hpp>
#include <dacoexec/lzma2_decoder.hpp>
#include <dacoexec/lzma_decoder.hpp>
#include <optional>

namespace dacoexec::seven_zip {
enum class method : std::uint8_t { copy, lzma, lzma2 };
enum class index_status : std::uint8_t { yielded, entry, done, cancelled };
inline constexpr unsigned entry_capacity = 1024;
inline constexpr unsigned folder_capacity = 512;
inline constexpr unsigned name_capacity = 4096;
inline constexpr unsigned coder_capacity = 3;

struct limits
{
  std::uint64_t max_input_bytes_ = std::numeric_limits<std::uint64_t>::max();
  std::uint64_t max_output_bytes_ = std::numeric_limits<std::uint64_t>::max();
  std::uint64_t max_folder_bytes_ = std::numeric_limits<std::uint64_t>::max();
  std::uint64_t max_total_bytes_ = std::numeric_limits<std::uint64_t>::max();
  std::size_t max_header_bytes_ = 1U << 20U;
  std::size_t max_expanded_header_bytes_ = 1U << 20U;
  std::uint32_t max_dictionary_bytes_ = 16U << 20U;
  unsigned max_entries_ = entry_capacity;
  unsigned max_folders_ = folder_capacity;
  unsigned max_name_bytes_ = name_capacity;
  unsigned max_coders_ = coder_capacity;
};
}// namespace dacoexec::seven_zip

namespace dacoexec::detail::seven_zip {
// NOLINTBEGIN(cppcoreguidelines-avoid-magic-numbers,readability-magic-numbers) 7z wire values.
using dacoexec::seven_zip::limits;
using dacoexec::seven_zip::method;
using dacoexec::seven_zip::index_status;
using dacoexec::seven_zip::entry_capacity;
using dacoexec::seven_zip::folder_capacity;
using dacoexec::seven_zip::name_capacity;
using dacoexec::seven_zip::coder_capacity;
using support::at_byte;
using bytes = std::span<std::byte const>;
using storage = std::span<std::byte>;
using status = result<void>;
using digest = std::optional<std::uint32_t>;
using outcome = codec::step_result;
using index_result = result<index_status>;
inline constexpr auto maximum = std::numeric_limits<std::uint64_t>::max();
inline constexpr unsigned prefix_size = 32;
inline constexpr std::array signature{ std::byte{ 0x37 },
  std::byte{ 0x7a },
  std::byte{ 0xbc },
  std::byte{ 0xaf },
  std::byte{ 0x27 },
  std::byte{ 0x1c } };

namespace id {
  inline constexpr unsigned end = 0;
  inline constexpr unsigned header = 1;
  inline constexpr unsigned archive_properties = 2;
  inline constexpr unsigned additional = 3;
  inline constexpr unsigned main = 4;
  inline constexpr unsigned files = 5;
  inline constexpr unsigned pack = 6;
  inline constexpr unsigned unpack = 7;
  inline constexpr unsigned substreams = 8;
  inline constexpr unsigned size = 9;
  inline constexpr unsigned crc = 10;
  inline constexpr unsigned folder = 11;
  inline constexpr unsigned unpack_size = 12;
  inline constexpr unsigned counts = 13;
  inline constexpr unsigned empty_stream = 14;
  inline constexpr unsigned empty_file = 15;
  inline constexpr unsigned anti = 16;
  inline constexpr unsigned name = 17;
  inline constexpr unsigned created = 18;
  inline constexpr unsigned accessed = 19;
  inline constexpr unsigned modified = 20;
  inline constexpr unsigned attributes = 21;
  inline constexpr unsigned encoded = 23;
  inline constexpr unsigned start = 24;
  inline constexpr unsigned dummy = 25;
}// namespace id

constexpr auto valid(limits policy) noexcept -> bool
{
  return policy.max_entries_ <= entry_capacity && policy.max_folders_ <= folder_capacity
         && policy.max_name_bytes_ <= name_capacity && policy.max_coders_ <= coder_capacity;
}

constexpr auto workspace(std::uint32_t dictionary) noexcept -> std::size_t
{
  if (dictionary < lzma::minimum_dictionary) { return 0; }
  return dacoexec::lzma2::decoder::workspace_size({ .dictionary_size_ = dictionary });
}

struct folder
{
  std::uint64_t offset_{};
  std::uint64_t packed_{};
  std::uint64_t plain_{};
  digest packed_crc_;
  digest plain_crc_;
  unsigned first_{};
  unsigned count_ = 1;
  unsigned coders_ = 1;
  method method_ = method::copy;
  lzma::properties props_{};
  xz::filters filters_{};

  [[nodiscard]] constexpr auto dictionary() const noexcept -> std::uint32_t
  { return method_ == method::copy ? 0U : props_.dictionary_size_; }
};

struct part
{
  std::uint64_t size_{};
  digest crc_;
};

constexpr auto marked(bytes bits, unsigned index) noexcept -> bool
{ return (std::to_integer<unsigned>(bits.subspan(index / 8).front()) & (0x80U >> (index % 8))) != 0; }

// A decoded header has no direct physical bit offset. Preserve the first failure.
struct cursor
{
  bytes rest_;
  std::uint64_t position_ = maximum;
  std::optional<failure> error_;

  [[nodiscard]] auto good() const noexcept -> bool { return !error_; }

  void fail(field item, errc code = errc::invalid_archive) noexcept
  {
    if (good()) { error_ = failure{ code, item }; }
  }

  void advance(std::size_t count) noexcept
  {
    rest_ = rest_.subspan(count);
    if (position_ != maximum) { position_ += count; }
  }

  auto take(std::size_t count) noexcept -> bytes
  {
    if (!good()) { return {}; }
    if (count > rest_.size()) {
      advance(rest_.size());
      error_ = at_byte(errc::truncated_archive, field::input, position_);
      return {};
    }
    auto const result = rest_.first(count);
    advance(count);
    return result;
  }

  auto peek() noexcept -> unsigned
  {
    if (rest_.empty() && good()) { error_ = at_byte(errc::truncated_archive, field::input, position_); }
    if (!good()) { return 0; }
    return std::to_integer<unsigned>(rest_.front());
  }

  auto accept(unsigned value) noexcept -> bool
  {
    if (peek() != value || !good()) { return false; }
    advance(1);
    return true;
  }

  void expect(unsigned value) noexcept
  {
    if (!accept(value) && good()) { error_ = at_byte(errc::invalid_archive, field::packet, position_); }
  }

  auto byte() noexcept -> unsigned
  {
    auto const value = peek();
    if (good()) { advance(1); }
    return value;
  }

  template<class T> auto little() noexcept -> T
  {
    auto const data = take(sizeof(T));
    return data.empty() ? T{} : support::read_le<T>(data.first<sizeof(T)>());
  }

  auto number() noexcept -> std::uint64_t
  {
    auto const first = byte();
    std::uint64_t value = 0;
    for (unsigned index = 0, mask = 0x80; index < 8; ++index, mask >>= 1U) {
      auto const shift = index * 8;
      if ((first & mask) == 0) { return value | (std::uint64_t{ first & (mask - 1) } << shift); }
      value |= std::uint64_t{ byte() } << shift;
    }
    return value;
  }

  auto bounded(unsigned cap, field item) noexcept -> unsigned
  {
    auto const value = number();
    if (value > cap) {
      fail(item, errc::capacity_exceeded);
      return 0;
    }
    return static_cast<unsigned>(value);
  }

  auto blob() noexcept -> bytes
  {
    auto const size = number();
    if (size > rest_.size()) {
      fail(field::payload_size);
      return {};
    }
    return take(static_cast<std::size_t>(size));
  }

  void internal() noexcept
  {
    if (!accept(0)) { fail(field::extra, errc::unsupported_coder); }
  }

  auto defined(unsigned count) noexcept -> bytes
  {
    if (accept(1)) { return {}; }
    expect(0);
    return take((count + 7) / 8);
  }

  void finish() noexcept
  {
    if (!rest_.empty()) { fail(field::end_of_stream); }
  }
};

class directory;
class reader;
// NOLINTEND(cppcoreguidelines-avoid-magic-numbers,readability-magic-numbers)
}// namespace dacoexec::detail::seven_zip
#endif
