//! XZ stream fields, checks, canonical integers and validated block descriptors.
#ifndef DACOEXEC_DETAIL_XZ_WIRE_HPP
#define DACOEXEC_DETAIL_XZ_WIRE_HPP
#include <dacoexec/detail/lzma2/wire.hpp>
#include <dacoexec/detail/support/crc32.hpp>
#include <dacoexec/detail/support/crc64.hpp>
#include <dacoexec/detail/xz/filters.hpp>// IWYU pragma: export

namespace dacoexec::xz {
enum class check : std::uint8_t { none = 0, crc32 = 1, crc64 = 4 };

struct limits
{
  std::uint64_t max_output_bytes_ = detail::lzma::unknown;
  std::uint64_t max_input_bytes_ = detail::lzma::unknown;
  std::uint64_t max_metadata_bytes_ = detail::lzma::unknown;
  std::uint64_t max_chunks_ = detail::lzma::unknown;
  std::uint64_t max_streams_ = detail::lzma::unknown;
  static constexpr std::size_t default_records = 4096;
  std::size_t max_records_ = default_records;
  std::uint32_t max_dictionary_bytes_ = lzma::properties{}.dictionary_size_;
};
}// namespace dacoexec::xz

namespace dacoexec::detail::xz {
using dacoexec::xz::check;
using dacoexec::xz::limits;
using lzma::bytes;
using lzma::status;
inline constexpr unsigned octet = lzma::octet;
inline constexpr std::array magic{ std::byte{ 0xfd },
  std::byte{ '7' },
  std::byte{ 'z' },
  std::byte{ 'X' },
  std::byte{ 'Z' },
  std::byte{} };
inline constexpr std::array tail{ std::byte{ 'Y' }, std::byte{ 'Z' } };
inline constexpr std::size_t stream_header = 12;
inline constexpr std::size_t maximum_header = 1024;
inline constexpr std::size_t record_bytes = 16;
inline constexpr std::uint64_t max_vli = (std::uint64_t{ 1 } << 63U) - 1;
inline constexpr std::uint64_t max_index = (std::uint64_t{ 1 } << 34U);
inline constexpr unsigned delta_id = 3;
inline constexpr unsigned lzma2_id = 0x21;
inline constexpr unsigned packed_flag = 0x40;
inline constexpr unsigned plain_flag = 0x80;

constexpr auto valid(check identifier) noexcept -> bool
{ return identifier == check::none || identifier == check::crc32 || identifier == check::crc64; }

constexpr auto check_size(check identifier) noexcept -> std::size_t
{
  if (identifier == check::none) { return 0; }
  return identifier == check::crc32 ? sizeof(std::uint32_t) : sizeof(std::uint64_t);
}

constexpr auto padding(std::uint64_t size) noexcept -> std::size_t
{ return static_cast<unsigned>((word - (size % word)) % word); }

inline auto extend(check identifier, std::uint64_t value, bytes data) noexcept -> std::uint64_t
{
  if (identifier == check::crc64) { return support::extend_crc64_xz(value, data); }
  if (identifier == check::crc32) { return support::extend_crc32(static_cast<std::uint32_t>(value), data); }
  return 0;
}

struct integer
{
  static constexpr unsigned bits = 7;
  static constexpr unsigned continuation = 1U << bits;
  static constexpr unsigned mask = continuation - 1;
  static constexpr unsigned maximum_shift = 8 * bits;
  std::uint64_t value_{};
  unsigned shift_{};
  std::uint64_t start_{};

  auto push(std::byte item, std::uint64_t bit) noexcept -> result<bool>
  {
    if (shift_ == 0) { start_ = bit; }
    auto const digit = std::to_integer<std::uint64_t>(item);
    if ((digit == 0 && shift_ != 0) || (digit >= continuation && shift_ == maximum_shift)) {
      return result<bool>::fail({ errc::invalid_frame, field::integer, start_ });
    }
    value_ |= (digit & mask) << shift_;
    shift_ += bits;
    return result<bool>::success(digit < continuation);
  }
};

struct extent
{
  std::uint64_t size_ = lzma::unknown;
  std::uint64_t position_{};
};

struct block
{
  filters filters_{};
  std::uint32_t dictionary_{};
  extent packed_{};
  extent plain_{};
};

class descriptor
{
  bytes data_;
  std::uint64_t start_;
  std::size_t next_ = 2;

  [[nodiscard]] auto position() const noexcept -> std::uint64_t { return start_ + (next_ * octet); }

  auto read(extent &output) noexcept -> status
  {
    integer number;
    output.position_ = position();
    while (next_ < data_.size()) {
      auto const result = number.push(data_.subspan(next_).front(), position());
      ++next_;
      if (auto const *error = result.error_if()) { return status::fail(*error); }
      if (*result.value_if()) {
        output.size_ = number.value_;
        return status::success();
      }
    }
    return status::fail({ errc::invalid_frame, field::integer, output.position_ });
  }

  auto filter(block &output, bool last) noexcept -> status
  {
    extent identifier;
    extent size;
    auto const method = read(identifier);
    if (!method.has_value()) { return method; }
    auto const length = read(size);
    if (!length.has_value()) { return length; }
    if (size.size_ > data_.size() - next_) {
      return status::fail({ errc::invalid_frame, field::payload_size, size.position_ });
    }
    auto const props = data_.subspan(next_, static_cast<unsigned>(size.size_));
    auto const bit = position();
    next_ += props.size();
    auto &chain = output.filters_;
    if (last && identifier.size_ == lzma2_id) {
      if (props.size() != 1) { return status::fail({ errc::invalid_frame, field::flags, size.position_ }); }
      output.dictionary_ = lzma2::dictionary_size(std::to_integer<unsigned>(props.front()));
      if (output.dictionary_ == 0) { return status::fail({ errc::invalid_frame, field::dictionary, bit }); }
    } else if (!last && identifier.size_ == delta_id && chain.delta_distance_ == 0) {
      if (props.size() != 1) { return status::fail({ errc::invalid_frame, field::flags, size.position_ }); }
      chain.delta_distance_ = std::to_integer<unsigned>(props.front()) + 1;
    } else if (!last && chain.delta_distance_ == 0 && chain.branch_ == bcj::none
               && (identifier.size_ == static_cast<unsigned>(bcj::arm)
                   || identifier.size_ == static_cast<unsigned>(bcj::powerpc))) {
      if (!props.empty() && props.size() != word) {
        return status::fail({ errc::invalid_frame, field::flags, size.position_ });
      }
      chain.branch_ = static_cast<bcj>(identifier.size_);
      if (!props.empty()) { chain.start_offset_ = support::read_u32_le(props.first<word>()); }
      if (!valid(chain)) { return status::fail({ errc::invalid_frame, field::flags, bit }); }
    } else {
      return status::fail({ errc::unsupported_coder, field::method, identifier.position_ });
    }
    return status::success();
  }

public:
  descriptor(bytes data, std::uint64_t start) noexcept : data_(data), start_(start) {}

  auto parse(block &output) noexcept -> status
  {
    constexpr unsigned reserved = 0x3c;
    auto const flags = std::to_integer<unsigned>(data_.subspan(1).front());
    if ((flags & reserved) != 0) { return status::fail({ errc::invalid_frame, field::reserved, start_ + octet }); }
    if ((flags & packed_flag) != 0) {
      auto const size = read(output.packed_);
      if (!size.has_value()) { return size; }
      if (output.packed_.size_ == 0) {
        return status::fail({ errc::invalid_frame, field::payload_size, output.packed_.position_ });
      }
    }
    if ((flags & plain_flag) != 0) {
      auto const size = read(output.plain_);
      if (!size.has_value()) { return size; }
    }
    auto const count = (flags & 3U) + 1;
    for (unsigned index = 0; index < count; ++index) {
      auto const added = filter(output, index + 1 == count);
      if (!added.has_value()) { return added; }
    }
    while (next_ < data_.size()) {
      if (data_.subspan(next_).front() != std::byte{}) {
        return status::fail({ errc::invalid_frame, field::padding, position() });
      }
      ++next_;
    }
    return status::success();
  }
};
}// namespace dacoexec::detail::xz
#endif
