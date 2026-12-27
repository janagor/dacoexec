//! LZ4 descriptor validation. Locations are relative to the initial FLG byte.
#ifndef DACOEXEC_DETAIL_LZ4_INPUT_DESCRIPTOR_HPP
#define DACOEXEC_DETAIL_LZ4_INPUT_DESCRIPTOR_HPP
#include <array>
#include <cstddef>
#include <cstdint>
#include <dacoexec/detail/lz4/frame_format.hpp>
#include <dacoexec/detail/support/byte.hpp>
#include <dacoexec/detail/support/endian.hpp>
#include <dacoexec/result.hpp>
#include <optional>
#include <span>

namespace dacoexec::detail::lz4 {
struct descriptor
{
  std::byte flags_{};
  std::size_t maximum_ = 0;
  std::optional<std::uint64_t> size_;

  [[nodiscard]] auto has(std::byte flag) const noexcept -> bool { return (flags_ & flag) != std::byte{}; }
};

inline constexpr std::size_t basic_descriptor = 2;
inline constexpr std::size_t sized_descriptor = basic_descriptor + sizeof(std::uint64_t);

[[nodiscard]] inline auto parse_descriptor(std::span<std::byte const> bytes, std::uint64_t start) noexcept
  -> result<descriptor>
{
  using outcome = result<descriptor>;
  constexpr std::byte version_mask{ 0xc0 };
  constexpr std::byte reserved{ 2 };
  constexpr std::byte dictionary_id{ 1 };
  constexpr auto bits = support::bits_per_byte;
  auto const missing = [&](field operation) noexcept -> outcome {
    return outcome::fail({ errc::truncated_input, operation, start + (bytes.size() * bits) });
  };
  if (bytes.size() < basic_descriptor) { return missing(bytes.empty() ? field::flags : field::window); }
  descriptor parsed{ .flags_ = bytes.front(), .size_ = std::nullopt };
  if ((parsed.flags_ & version_mask) != version || parsed.has(reserved)) {
    return outcome::fail({ errc::invalid_archive, field::flags, start });
  }
  if (parsed.has(dictionary_id)) { return outcome::fail({ errc::unsupported_coder, field::dictionary, start }); }
  for (std::size_t i = 0; i < identifiers.size(); ++i) {
    if (identifiers.at(i) == bytes.subspan(1).front()) { parsed.maximum_ = maxima.at(i); }
  }
  if (parsed.maximum_ == 0) { return outcome::fail({ errc::invalid_archive, field::window, start + bits }); }
  auto const size = parsed.has(content_size) ? sized_descriptor : basic_descriptor;
  if (bytes.size() < size) { return missing(field::plain_size); }
  if (size == sized_descriptor) {
    parsed.size_ = support::read_le<std::uint64_t>(bytes.subspan<basic_descriptor, sizeof(std::uint64_t)>());
  }
  if (bytes.size() == size) { return missing(field::header_checksum); }
  if (bytes.subspan(size).front() != header_check(bytes.first(size))) {
    return outcome::fail({ errc::checksum_mismatch, field::header_checksum, start + (size * bits) });
  }
  return outcome::success(parsed);
}
}// namespace dacoexec::detail::lz4
#endif
