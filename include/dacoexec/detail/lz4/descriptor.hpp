//! LZ4 frame descriptor fields.
#ifndef DACOEXEC_DETAIL_LZ4_DESCRIPTOR_HPP
#define DACOEXEC_DETAIL_LZ4_DESCRIPTOR_HPP
#include <array>
#include <cstddef>
#include <cstdint>
#include <dacoexec/detail/concepts.hpp>
#include <dacoexec/detail/io/frame_reader.hpp>
#include <dacoexec/detail/lz4/input_descriptor.hpp>
#include <dacoexec/detail/lz4/xxh32.hpp>
#include <dacoexec/detail/support/byte.hpp>
#include <dacoexec/detail/support/endian.hpp>
#include <dacoexec/error.hpp>
#include <optional>
#include <ranges>
#include <span>

namespace dacoexec::detail::lz4 {
using io::frame_reader;

[[nodiscard]] inline auto block_id(std::size_t maximum) -> std::byte
{
  for (std::size_t i = 0; i < maxima.size(); ++i) {
    if (maxima.at(i) == maximum) { return identifiers.at(i); }
  }
  throw exception(errc::invalid_argument, "Invalid LZ4 frame block maximum");
}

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
