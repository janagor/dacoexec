//! Shared archive metadata and seekable byte sources.
#ifndef DACOEXEC_ARCHIVE_HPP
#define DACOEXEC_ARCHIVE_HPP

#include <algorithm>
#include <concepts>
#include <cstddef>
#include <cstdint>
#include <dacoexec/encoder.hpp>
#include <optional>
#include <span>

namespace dacoexec::archive {
enum class kind : std::uint8_t { regular, directory };
enum class timestamp_format : std::uint8_t { dos, unix_seconds, filetime };

struct timestamp
{
  std::uint64_t value_;
  timestamp_format format_;
};

//! Name bytes are borrowed. No path interpretation or character set conversion.
struct entry
{
  std::span<std::byte const> name_;
  std::uint64_t index_{};
  std::optional<std::uint64_t> size_;
  std::optional<std::uint64_t> compressed_size_;
  std::optional<timestamp> modified_;
  kind kind_ = kind::regular;
  bool verified_ = false;
};

//! A successful nonempty read may be short. final_ means physical EOF.
template<class Source>
concept range_source = requires(Source &source, std::uint64_t const offset, std::span<std::byte> page) {
  { source(offset, page) } noexcept -> std::same_as<read_result>;
};

struct memory_source
{
  std::span<std::byte const> bytes_;

  auto operator()(std::uint64_t offset, std::span<std::byte> output) const noexcept -> read_result
  {
    if (offset > bytes_.size()) { return { .failed_ = true }; }
    auto const tail = bytes_.subspan(static_cast<std::size_t>(offset));
    auto const count = std::min(tail.size(), output.size());
    std::ranges::copy(tail.first(count), output.begin());
    return { .count_ = count, .final_ = count == tail.size() };
  }
};
}// namespace dacoexec::archive
#endif
