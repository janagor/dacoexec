//! A single context per alphabet, greedy within-block matches, stored fallback.
#ifndef DACOEXEC_DETAIL_BROTLI_ENCODE_HPP
#define DACOEXEC_DETAIL_BROTLI_ENCODE_HPP
#include <dacoexec/detail/brotli/prefix.hpp>
#include <dacoexec/detail/deflate/bits.hpp>
#include <dacoexec/detail/lz77/matcher.hpp>

namespace dacoexec::detail::brotli {
inline constexpr unsigned page_size = 65536;
inline constexpr unsigned short_width = 16;

struct command
{
  unsigned insert_{};
  unsigned copy_{};
  unsigned distance_{};
};

inline auto parse(bytes part, std::size_t limit) -> std::vector<command>
{
  std::vector<command> result;
  lz77::bounded_matcher<page_size, page_size> matcher(part, {});
  unsigned pending{};
  matcher.parse([&](lz77::token token) -> void {
    auto const length = static_cast<unsigned>(token.length_);
    if (token.distance_ == 0 || token.distance_ > limit) {
      pending += length;
      return;
    }
    result.push_back({ .insert_ = pending, .copy_ = length, .distance_ = static_cast<unsigned>(token.distance_) });
    pending = 0;
  });
  // The final copy length is ignored when the inserted bytes complete MLEN.
  if (pending != 0) { result.push_back({ .insert_ = pending, .copy_ = 2, .distance_ = 0 }); }
  return result;
}

// NOLINTBEGIN(cppcoreguidelines-avoid-magic-numbers,readability-magic-numbers) Sections 3..5 code widths and alphabets.
constexpr auto range_index(auto const &ranges, unsigned length) noexcept -> unsigned
{
  unsigned index{};
  while (index + 1 < ranges.size() && ranges.at(index + 1).base_ <= length) { ++index; }
  return index;
}

constexpr auto combine(unsigned insert, unsigned copy) noexcept -> unsigned
{
  // Use only groups with an explicit distance code.
  unsigned group = 2;
  while (groups.at(group).insert_ != (insert & ~7U) || groups.at(group).copy_ != (copy & ~7U)) { ++group; }
  return (group * 64) + ((insert % 8) * 8) + (copy % 8);
}

template<class Bits> class compressed_writer
{
  std::reference_wrapper<Bits> bits_;
  status ok_ = status::success();

  void put(unsigned value, unsigned width)
  {
    if (width > short_width) {
      put(value & 0xffffU, short_width);
      value >>= short_width;
      width -= short_width;
    }
    if (ok_.has_value()) { ok_ = bits_.get().write(value, width); }
  }

  void symbol(unsigned value, unsigned width)
  {
    if (ok_.has_value()) { ok_ = bits_.get().write_code(value, width); }
  }

  // A single code-length symbol suffices for the two power-of-two alphabets.
  void fixed(unsigned width)
  {
    put(0, 2);
    for (auto code : order) {
      if (code == width) {
        put(7, 4);
      } else {
        put(0, 2);
      }
    }
  }

  // 320 9-bit and 384 10-bit codewords form one complete tree.
  static constexpr unsigned short_count = 320;

  void command_tree()
  {
    put(0, 2);
    for (auto code : order) {
      if (code == 9 || code == 10) {
        put(7, 4);
      } else {
        put(0, 2);
      }
      if (code == 10) { break; }
    }
    for (unsigned i = 0; i < command_codes; ++i) { put(i < short_count ? 0 : 1, 1); }
  }

  void lengths(command item)
  {
    auto const insert = range_index(insert_ranges, item.insert_);
    auto const copy = range_index(copy_ranges, item.copy_);
    auto const code = combine(insert, copy);
    if (code < short_count) {
      symbol(code, 9);
    } else {
      symbol(code + short_count, 10);
    }
    auto const first = insert_ranges.at(insert);
    auto const second = copy_ranges.at(copy);
    put(item.insert_ - first.base_, first.bits_);
    put(item.copy_ - second.base_, second.bits_);
  }

  void distance(unsigned value)
  {
    distance_parameters const params{};
    unsigned code = last_codes;
    while (value >= params.distance({ .symbol_ = code + 1, .extra_ = 0 })) { ++code; }
    symbol(code, 6);
    put(value - params.distance({ .symbol_ = code, .extra_ = 0 }), params.bits(code));
  }

public:
  explicit compressed_writer(Bits &bits) : bits_(bits) {}

  auto write(bytes part, std::span<command const> sequence) -> status
  {
    // One type per category, no direct or postfix bits, mode zero, one tree per group.
    put(0, 13);
    fixed(octet);
    command_tree();
    fixed(6);
    for (auto item : sequence) {
      lengths(item);
      for (auto value : part.first(item.insert_)) { symbol(std::to_integer<unsigned>(value), octet); }
      part = part.subspan(item.insert_);
      if (item.distance_ != 0) {
        distance(item.distance_);
        part = part.subspan(item.copy_);
      }
    }
    return ok_;
  }
};

// NOLINTEND(cppcoreguidelines-avoid-magic-numbers,readability-magic-numbers)
}// namespace dacoexec::detail::brotli
#endif
