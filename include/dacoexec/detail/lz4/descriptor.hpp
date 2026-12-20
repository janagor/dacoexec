//! LZ4 frame descriptor fields.
#ifndef DACOEXEC_DETAIL_LZ4_DESCRIPTOR_HPP
#define DACOEXEC_DETAIL_LZ4_DESCRIPTOR_HPP
#include <array>
#include <cstddef>
#include <cstdint>
#include <dacoexec/detail/concepts.hpp>
#include <dacoexec/detail/io/frame_reader.hpp>
#include <dacoexec/detail/lz4/xxh32.hpp>
#include <dacoexec/detail/support/byte.hpp>
#include <dacoexec/detail/support/endian.hpp>
#include <dacoexec/error.hpp>
#include <optional>
#include <ranges>
#include <span>

namespace dacoexec::detail::lz4 {
inline constexpr std::uint32_t frame_magic = 0x184d2204U;
inline constexpr std::uint32_t skip_magic = 0x184d2a50U;
inline constexpr std::uint32_t skip_mask = 0xfffffff0U;
inline constexpr std::byte version{ 0x40 };
inline constexpr std::byte independent{ 0x20 };
inline constexpr std::byte block_check{ 0x10 };
inline constexpr std::byte content_size{ 0x08 };
inline constexpr std::byte content_check{ 0x04 };
inline constexpr std::array<std::size_t, 4> maxima{ 65536, 262144, 1048576, 4194304 };
inline constexpr std::array identifiers{ std::byte{ 0x40 }, std::byte{ 0x50 }, std::byte{ 0x60 }, std::byte{ 0x70 } };

using io::frame_reader;

struct descriptor
{
  std::byte flags_{};
  std::size_t maximum_ = 0;
  std::optional<std::uint64_t> size_;

  [[nodiscard]] auto has(std::byte flag) const -> bool { return (flags_ & flag) != std::byte{}; }
};

[[nodiscard]] inline auto block_id(std::size_t maximum) -> std::byte
{
  for (std::size_t i = 0; i < maxima.size(); ++i) {
    if (maxima.at(i) == maximum) { return identifiers.at(i); }
  }
  throw exception(errc::invalid_argument, "Invalid LZ4 frame block maximum");
}

[[nodiscard]] inline auto header_check(std::span<std::byte const> bytes) -> std::byte
{ return static_cast<std::byte>(checksum(bytes) >> support::bits_per_byte); }

template<byte_input_range R> [[nodiscard]] auto read_descriptor(frame_reader<R> &input) -> descriptor
{
  constexpr std::byte version_mask{ 0xc0 };
  constexpr std::byte reserved{ 2 };
  constexpr std::byte dictionary_id{ 1 };
  constexpr std::size_t required = 2;
  std::array<std::byte, required + sizeof(std::uint64_t)> fields{};
  auto bytes = std::span(fields).first(required);
  input.read(bytes);
  descriptor result{ .flags_ = bytes.front(), .size_ = std::nullopt };
  if ((result.flags_ & version_mask) != version || result.has(reserved)) {
    throw exception(errc::invalid_archive, "Invalid LZ4 flags or version");
  }
  if (result.has(dictionary_id)) { throw exception(errc::unsupported_coder, "Unsupported LZ4 dictionary ID"); }
  for (std::size_t i = 0; i < identifiers.size(); ++i) {
    if (identifiers.at(i) == bytes.back()) { result.maximum_ = maxima.at(i); }
  }
  if (result.maximum_ == 0) { throw exception(errc::invalid_archive, "Invalid LZ4 block descriptor"); }
  if (result.has(content_size)) {
    auto size = std::span(fields).template subspan<required>();
    input.read(size);
    result.size_ = support::read_le<std::uint64_t>(size);
    bytes = fields;
  }
  if (input.next() != header_check(bytes)) { throw exception(errc::checksum_mismatch, "Invalid LZ4 header checksum"); }
  return result;
}
}// namespace dacoexec::detail::lz4
#endif
