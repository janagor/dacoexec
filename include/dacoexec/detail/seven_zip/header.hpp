//! Serialize a bounded plain 7z header and its UTF-16LE names.
#ifndef DACOEXEC_DETAIL_SEVEN_ZIP_HEADER_HPP
#define DACOEXEC_DETAIL_SEVEN_ZIP_HEADER_HPP
#include <algorithm>
#include <dacoexec/detail/seven_zip/wire.hpp>
#include <string_view>
#include <vector>

namespace dacoexec::seven_zip {
struct file
{
  std::string_view name_;
  std::span<std::byte const> data_;
  method method_ = method::copy;
  archive::kind kind_ = archive::kind::regular;
  std::optional<std::uint64_t> modified_ = std::nullopt;
};

struct encode_options
{
  limits limits_{};
  lzma::properties properties_{};
  xz::filters filters_{};
};
}// namespace dacoexec::seven_zip

namespace dacoexec::detail::seven_zip {
// NOLINTBEGIN(cppcoreguidelines-avoid-magic-numbers,readability-magic-numbers) 7z wire values.
using dacoexec::seven_zip::file;
using dacoexec::seven_zip::encode_options;
using files_view = std::span<file const>;
using folders_view = std::span<folder const>;

struct buffer
{
  std::size_t cap_;
  std::vector<std::byte> data_;
  bool full_{};

  explicit buffer(std::size_t cap) : cap_(cap) {}

  void byte(unsigned value)
  {
    if (data_.size() == cap_) {
      full_ = true;
      return;
    }
    data_.push_back(static_cast<std::byte>(value));
  }

  void append(bytes data)
  {
    if (data.size() > cap_ - data_.size()) {
      full_ = true;
      return;
    }
    data_.insert(data_.end(), data.begin(), data.end());
  }

  template<class T> void little(T value) { append(support::write_le(value)); }

  void number(std::uint64_t value)
  {
    unsigned first = 0;
    unsigned width = 0;
    for (; width < 8; ++width) {
      if (value < (std::uint64_t{ 1 } << (7 * (width + 1)))) {
        first |= static_cast<unsigned>(value >> (width * 8));
        break;
      }
      first |= 0x80U >> width;
    }
    byte(first);
    for (unsigned index = 0; index < width; ++index) { byte(static_cast<unsigned>(value >> (index * 8))); }
  }

  void property(unsigned key, buffer const &value)
  {
    byte(key);
    number(value.data_.size());
    append(value.data_);
    if (value.full_) { full_ = true; }
  }

  static auto codepoint(std::string_view text, std::size_t &index) -> unsigned
  {
    auto const first = static_cast<unsigned char>(text.at(index++));
    unsigned value = first;
    if (first >= 0x80) {
      if (first < 0xc2 || first > 0xf4) { return 0; }
      unsigned const count = 1U + static_cast<unsigned>(first >= 0xe0) + static_cast<unsigned>(first >= 0xf0);
      if (count > text.size() - index) { return 0; }
      value &= 0x3fU >> count;
      for (unsigned remaining = count; remaining > 0; --remaining) {
        auto const part = static_cast<unsigned char>(text.at(index++));
        if ((part & 0xc0U) != 0x80) { return 0; }
        value = (value << 6U) | (part & 0x3fU);
      }
      if ((count == 2 && value < 0x800) || (count == 3 && value < 0x10000)) { return 0; }
    }
    return value;
  }

  auto name(std::string_view text) -> bool
  {
    if (text.empty()) { return false; }
    for (std::size_t index = 0; index < text.size();) {
      auto value = codepoint(text, index);
      if (value == 0 || high_surrogate(value) || low_surrogate(value) || value > 0x10ffff) { return false; }
      if (value >= 0x10000) {
        value -= 0x10000;
        little(static_cast<std::uint16_t>(0xd800U + (value >> 10U)));
        value = 0xdc00U + (value & 0x3ffU);
      }
      little(static_cast<std::uint16_t>(value));
    }
    little(std::uint16_t{});
    return true;
  }

  void graph(folder const &item)
  {
    number(item.coders_);
    switch (item.method_) {
    case method::copy:
      byte(1);
      byte(0);
      break;
    case method::lzma:
      byte(0x23);
      byte(3);
      byte(1);
      byte(1);
      byte(5);
      byte(std::to_integer<unsigned>(lzma::pack(item.props_)));
      little(item.props_.dictionary_size_);
      break;
    case method::lzma2:
      byte(0x21);
      byte(0x21);
      byte(1);
      byte(std::to_integer<unsigned>(lzma2::dictionary_property(item.props_.dictionary_size_)));
      break;
    }
    if (item.filters_.delta_distance_ != 0) {
      byte(0x21);
      byte(3);
      byte(1);
      byte(item.filters_.delta_distance_ - 1);
    }
    if (item.filters_.branch_ != xz::bcj::none) {
      byte(4);
      byte(3);
      byte(3);
      if (item.filters_.branch_ == xz::bcj::arm) {
        byte(5);
        byte(1);
      } else {
        byte(2);
        byte(5);
      }
    }
    for (unsigned index = 1; index < item.coders_; ++index) {
      number(index);
      number(index - 1);
    }
  }

  void streams(folders_view packed)
  {
    byte(id::main);
    byte(id::pack);
    number(0);
    number(packed.size());
    byte(id::size);
    for (auto const &item : packed) { number(item.packed_); }
    byte(id::crc);
    byte(1);
    for (auto const &item : packed) { little(item.packed_crc_.value_or(0)); }
    byte(id::end);
    byte(id::unpack);
    byte(id::folder);
    number(packed.size());
    byte(0);
    for (auto const &item : packed) { graph(item); }
    byte(id::unpack_size);
    for (auto const &item : packed) {
      for (unsigned index = 0; index < item.coders_; ++index) { number(item.plain_); }
    }
    byte(id::crc);
    byte(1);
    for (auto const &item : packed) { little(item.plain_crc_.value_or(0)); }
    byte(id::end);
    byte(id::end);
  }

  void bitmap(files_view inputs, auto selected, auto enabled)
  {
    unsigned bits = 0;
    unsigned mask = 0x80;
    for (auto const &input : inputs) {
      if (!selected(input)) { continue; }
      if (enabled(input)) { bits |= mask; }
      mask >>= 1U;
      if (mask == 0) {
        byte(bits);
        bits = 0;
        mask = 0x80;
      }
    }
    if (mask != 0x80) { byte(bits); }
  }

  auto directory(files_view inputs, folders_view packed) -> status
  {
    byte(id::header);
    if (!packed.empty()) { streams(packed); }
    byte(id::files);
    number(inputs.size());
    auto const all = [](file const &) -> bool { return true; };
    if (inputs.size() != packed.size()) {
      auto const empty = [](file const &item) -> bool { return item.data_.empty(); };
      buffer flags(cap_);
      flags.bitmap(inputs, all, empty);
      property(id::empty_stream, flags);
      flags.data_.clear();
      flags.bitmap(inputs, empty, [](file const &item) -> bool { return item.kind_ == archive::kind::regular; });
      property(id::empty_file, flags);
    }
    buffer names(cap_);
    names.byte(0);
    for (auto const &input : inputs) {
      // Serializing each name in order mutates the header buffer.
      // cppcheck-suppress useStlAlgorithm
      if (!names.name(input.name_)) { return status::fail({ errc::invalid_argument, field::name }); }
    }
    property(id::name, names);
    auto const dated = [](file const &item) -> bool { return item.modified_.has_value(); };
    if (std::ranges::any_of(inputs, dated)) {
      buffer times(cap_);
      times.byte(0);
      times.bitmap(inputs, all, dated);
      times.byte(0);
      for (auto const &item : inputs) {
        if (item.modified_) { times.little(*item.modified_); }
      }
      property(id::modified, times);
    }
    byte(id::end);
    byte(id::end);
    if (full_) { return status::fail({ errc::capacity_exceeded, field::extra }); }
    return status::success();
  }
};

inline auto signature_header(std::uint64_t packed, bytes header) -> std::array<std::byte, prefix_size>
{
  std::array<std::byte, prefix_size> data{};
  auto const output = storage(data);
  std::ranges::copy(signature, output.begin());
  data.at(7) = std::byte{ 4 };
  std::ranges::copy(support::write_le(packed), output.subspan(12).begin());
  std::ranges::copy(support::write_le<std::uint64_t>(header.size()), output.subspan(20).begin());
  std::ranges::copy(support::write_u32_le(support::crc32(header)), output.subspan(28).begin());
  std::ranges::copy(support::write_u32_le(support::crc32(bytes(output).subspan(12))), output.subspan(8).begin());
  return data;
}

// NOLINTEND(cppcoreguidelines-avoid-magic-numbers,readability-magic-numbers)
}// namespace dacoexec::detail::seven_zip
#endif
