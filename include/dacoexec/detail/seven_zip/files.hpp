//! Length-delimited file properties and bounded UTF-16LE to UTF-8 conversion.
#ifndef DACOEXEC_DETAIL_SEVEN_ZIP_FILES_HPP
#define DACOEXEC_DETAIL_SEVEN_ZIP_FILES_HPP
#include <algorithm>
#include <bitset>
#include <dacoexec/detail/seven_zip/wire.hpp>

namespace dacoexec::detail::seven_zip {
// NOLINTBEGIN(cppcoreguidelines-avoid-magic-numbers,readability-magic-numbers) 7z wire values.
constexpr auto high_surrogate(unsigned value) noexcept -> bool { return value >= 0xd800 && value < 0xdc00; }

constexpr auto low_surrogate(unsigned value) noexcept -> bool { return value >= 0xdc00 && value < 0xe000; }

constexpr auto nonzero(std::byte value) noexcept -> bool { return value != std::byte{}; }

inline auto read_name(cursor &input, storage name) noexcept -> bytes
{
  std::size_t written = 0;
  while (input.good()) {
    unsigned value = input.little<std::uint16_t>();
    if (value == 0) { break; }
    if (low_surrogate(value)) {
      input.fail(field::name);
      break;
    }
    if (high_surrogate(value)) {
      auto const low = input.little<std::uint16_t>();
      if (!low_surrogate(low)) {
        input.fail(field::name);
        break;
      }
      value = 0x10000U + ((value - 0xd800U) << 10U) + (low - 0xdc00U);
    }
    unsigned count = 1;
    if (value >= 0x80) { count = 2; }
    if (value >= 0x800) { count = 3; }
    if (value >= 0x10000) { count = 4; }
    if (count > name.size() - written) {
      input.fail(field::name, errc::capacity_exceeded);
      break;
    }
    auto const part = name.subspan(written, count);
    for (auto offset = count - 1; offset != 0; --offset) {
      part.subspan(offset).front() = static_cast<std::byte>(0x80U | (value & 0x3fU));
      value >>= 6U;
    }
    constexpr std::array prefix{ 0U, 0U, 0xc0U, 0xe0U, 0xf0U };
    part.front() = static_cast<std::byte>(prefix.at(count) | value);
    written += count;
  }
  return name.first(written);
}

struct files
{
  unsigned count_{};
  unsigned empty_{};
  bytes no_stream_;
  bytes regular_;
  bytes names_;
  std::array<std::optional<archive::timestamp>, entry_capacity> modified_;
  std::bitset<32> seen_;

  void start(cursor &input, limits const &policy) noexcept
  {
    count_ = input.bounded(policy.max_entries_, field::member_count);
    empty_ = 0;
    no_stream_ = regular_ = names_ = {};
    seen_.reset();
    std::ranges::fill(std::span(modified_).first(count_), std::nullopt);
  }

  void mask(cursor &input, unsigned key) noexcept
  {
    if (key == id::empty_stream) {
      no_stream_ = input.take((count_ + 7) / 8);
      for (unsigned index = 0; index < count_ && input.good(); ++index) {
        if (marked(no_stream_, index)) { ++empty_; }
      }
      return;
    }
    if (!seen_.test(id::empty_stream)) {
      input.fail(field::packet);
      return;
    }
    auto const bits = input.take((empty_ + 7) / 8);
    if (key == id::empty_file) {
      regular_ = bits;
    } else if (std::ranges::any_of(bits, nonzero)) {
      input.fail(field::flags, errc::unsupported_coder);
    }
  }

  void values(cursor &input, unsigned key) noexcept
  {
    auto const defined = input.defined(count_);
    input.internal();
    for (unsigned index = 0; index < count_ && input.good(); ++index) {
      if (!defined.empty() && !marked(defined, index)) { continue; }
      if (key == id::attributes) {
        static_cast<void>(input.little<std::uint32_t>());
      } else {
        auto const stamp = input.little<std::uint64_t>();
        if (key == id::modified) {
          modified_.at(index) = archive::timestamp{ .value_ = stamp, .format_ = archive::timestamp_format::filetime };
        }
      }
    }
  }

  void parse(cursor &input, unsigned key) noexcept
  {
    if (key < seen_.size() && key != id::dummy) {
      if (seen_.test(key)) {
        input.fail(field::packet);
        return;
      }
      seen_.set(key);
    }
    switch (key) {
    case id::empty_stream:
    case id::empty_file:
    case id::anti:
      mask(input, key);
      break;
    case id::created:
    case id::accessed:
    case id::modified:
    case id::attributes:
      values(input, key);
      break;
    case id::name:
      input.internal();
      names_ = input.rest_;
      input.advance(names_.size());
      break;
    case id::start:
      input.fail(field::flags, errc::unsupported_coder);
      break;
    case id::dummy:
      if (input.rest_.size() > codec::step_slice) {
        input.fail(field::extra, errc::capacity_exceeded);
        return;
      }
      if (std::ranges::any_of(input.rest_, nonzero)) {
        input.fail(field::padding);
        return;
      }
      input.advance(input.rest_.size());
      break;
    default:
      input.advance(input.rest_.size());
      break;
    }
    input.finish();
  }
};

// NOLINTEND(cppcoreguidelines-avoid-magic-numbers,readability-magic-numbers)
}// namespace dacoexec::detail::seven_zip
#endif
