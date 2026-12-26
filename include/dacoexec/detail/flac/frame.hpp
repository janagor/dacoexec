//! RFC 9639 frame headers and incremental MSB-first fields.
#ifndef DACOEXEC_DETAIL_FLAC_FRAME_HPP
#define DACOEXEC_DETAIL_FLAC_FRAME_HPP
#include <dacoexec/detail/codec/step.hpp>
#include <dacoexec/detail/flac/wire.hpp>
#include <dacoexec/detail/support/flac_crc.hpp>

namespace dacoexec::detail::flac {
using outcome = codec::step_result;

constexpr auto more() noexcept -> outcome { return outcome::success(step_status::yielded); }

// NOLINTBEGIN(cppcoreguidelines-avoid-magic-numbers,readability-magic-numbers) Section 9.1 field values.
struct frame_header
{
  std::uint64_t number_{};
  unsigned block_{};
  unsigned assignment_{};
  bool variable_{};
};

struct header_fields
{
  unsigned code_{};
  unsigned block_{};
  unsigned rate_{};
  unsigned extra_block_{};
  unsigned extra_rate_{};

  [[nodiscard]] auto extent() const noexcept -> unsigned { return 5 + code_ + extra_block_ + extra_rate_; }
};

inline auto header_size(bytes header, std::uint64_t start) noexcept -> result<header_fields>
{
  using parsed = result<header_fields>;
  auto const sync = value(header.first(2));
  if ((sync & 0xfffeU) != 0xfff8U) { return parsed::fail({ errc::invalid_frame, field::signature, start }); }
  auto const sizes = std::to_integer<unsigned>(header.subspan(2).front());
  auto const block = sizes >> 4U;
  auto const rate = sizes & 15U;
  if (block == 0) { return parsed::fail({ errc::invalid_frame, field::block_count, start + 16 }); }
  if (rate == 15) { return parsed::fail({ errc::invalid_frame, field::flags, start + 20 }); }
  auto const lead = std::to_integer<std::uint8_t>(header.subspan(4).front());
  auto const ones = static_cast<unsigned>(std::countl_one(lead));
  if (ones == 1 || ones > 6 + (sync & 1U)) { return parsed::fail({ errc::invalid_frame, field::integer, start + 32 }); }
  return parsed::success({ .code_ = std::max(1U, ones),
    .block_ = block,
    .rate_ = rate,
    .extra_block_ = block == 6 || block == 7 ? block - 5 : 0,
    .extra_rate_ = rate < 12 ? 0U : std::min(2U, rate - 11) });
}

inline auto parse_number(bytes code, std::uint64_t start) noexcept -> result<std::uint64_t>
{
  using parsed = result<std::uint64_t>;
  if (code.size() == 1) { return parsed::success(std::to_integer<unsigned>(code.front())); }
  auto const mask = (1U << (7 - code.size())) - 1;
  std::uint64_t number = std::to_integer<unsigned>(code.front()) & mask;
  for (auto byte : code.subspan(1)) {
    auto const next = std::to_integer<unsigned>(byte);
    if ((next & 0xc0U) != 0x80) { return parsed::fail({ errc::invalid_frame, field::integer, start }); }
    number = (number << 6U) | (next & 63U);
  }
  if (number_size(number) != code.size()) { return parsed::fail({ errc::invalid_frame, field::integer, start }); }
  return parsed::success(number);
}

inline auto block_length(header_fields fields, bytes extra) noexcept -> unsigned
{
  if (fields.extra_block_ != 0) { return 1 + value(extra.first(fields.extra_block_)); }
  if (fields.block_ == 1) { return 192; }
  if (fields.block_ <= 5) { return 144U << fields.block_; }
  return 1U << fields.block_;
}

inline auto sample_rate(header_fields fields, bytes extra) noexcept -> unsigned
{
  constexpr std::array<unsigned, 12> rates{
    0, 88200, 176400, 192000, 8000, 16000, 22050, 24000, 32000, 44100, 48000, 96000
  };
  if (fields.extra_rate_ == 0) { return rates.at(fields.rate_); }
  auto const number = value(extra.subspan(fields.extra_block_, fields.extra_rate_));
  if (fields.rate_ == 12) { return number * 1000; }
  return fields.rate_ == 14 ? number * 10 : number;
}

inline auto parse_header(bytes header, header_fields fields, stream_info const &info, std::uint64_t start) noexcept
  -> result<frame_header>
{
  using parsed = result<frame_header>;
  auto const checksum = support::extend_flac_crc8(0, header.first(header.size() - 1));
  if (header.back() != static_cast<std::byte>(checksum)) {
    return parsed::fail({ errc::checksum_mismatch, field::header_checksum, start + ((header.size() - 1) * octet) });
  }
  auto const number = parse_number(header.subspan(4, fields.code_), start + 32);
  if (auto const *bad = number.error_if()) { return parsed::fail(*bad); }
  auto const flags = std::to_integer<unsigned>(header.subspan(3).front());
  if ((flags & 1U) != 0) { return parsed::fail({ errc::invalid_frame, field::reserved, start + 31 }); }
  auto const assignment = flags >> 4U;
  auto const precision = (flags >> 1U) & 7U;
  if (assignment > mid_side) { return parsed::fail({ errc::invalid_frame, field::flags, start + 24 }); }
  if (precision == 3) { return parsed::fail({ errc::invalid_frame, field::flags, start + 28 }); }
  auto const channels = assignment >= side_left ? 2U : assignment + 1;
  if (channels != info.format_.channels_) {
    return parsed::fail({ errc::unsupported_coder, field::flags, start + 24 });
  }
  constexpr std::array<unsigned, 8> depths{ 0, 8, 12, 0, 16, 20, 24, 32 };
  if (precision != 0 && depths.at(precision) != info.format_.bits_per_sample_) {
    return parsed::fail({ errc::unsupported_coder, field::flags, start + 28 });
  }
  auto const extra = header.subspan(4 + fields.code_);
  if (fields.rate_ != 0 && sample_rate(fields, extra) != info.format_.sample_rate_) {
    return parsed::fail({ errc::unsupported_coder, field::flags, start + 20 });
  }
  auto const block = block_length(fields, extra);
  if (block > info.max_block_) { return parsed::fail({ errc::invalid_frame, field::block_count, start + 16 }); }
  return parsed::success({ .number_ = *number.value_if(),
    .block_ = block,
    .assignment_ = assignment,
    .variable_ = (header.subspan(1).front() & std::byte{ 1 }) != std::byte{} });
}

// NOLINTEND(cppcoreguidelines-avoid-magic-numbers,readability-magic-numbers)

struct bit_state
{
  std::uint64_t buffer_{};
  unsigned pending_{};
  std::uint16_t crc_{};
};

struct input
{
  codec::step_io &pages_;// NOLINT(cppcoreguidelines-avoid-const-or-ref-data-members)
  bit_state &bits_;// NOLINT(cppcoreguidelines-avoid-const-or-ref-data-members)
  outcome result_ = more();

  [[nodiscard]] auto position() const noexcept -> std::uint64_t { return pages_.state_.progress_.bit_offset_; }

  void fail(field item, std::optional<std::uint64_t> position = std::nullopt) noexcept
  { result_ = outcome::fail({ errc::invalid_payload, item, position }); }

  auto move(unsigned width) noexcept -> bool
  {
    auto const moved = codec::advance_count(pages_.state_.progress_.bit_offset_, width, field::input);
    if (auto const *bad = moved.error_if()) {
      result_ = outcome::fail(*bad);
      return false;
    }
    return true;
  }

  auto read(unsigned width, std::uint64_t &output) noexcept -> bool
  {
    // At most a 33-bit side sample plus seven unused bits. Do not fetch
    // any following field or retain input pages between calls.
    while (bits_.pending_ < width) {
      if (pages_.input_.empty()) {
        if (pages_.state_.final_ && !move(bits_.pending_)) { return false; }
        result_ = pages_.missing(errc::truncated_input, field::input);
        return false;
      }
      auto const part = pages_.input_.first(1);
      auto const consumed = pages_.consume(1, false);
      if (auto const *bad = consumed.error_if()) {
        result_ = outcome::fail(*bad);
        return false;
      }
      bits_.crc_ = support::extend_flac_crc16(bits_.crc_, part);
      bits_.buffer_ = (bits_.buffer_ << octet) | std::to_integer<unsigned>(part.front());
      bits_.pending_ += octet;
    }
    if (!move(width)) { return false; }
    bits_.pending_ -= width;
    output = bits_.buffer_ >> bits_.pending_;
    bits_.buffer_ &= (std::uint64_t{ 1 } << bits_.pending_) - 1;
    return true;
  }
};

struct samples
{
  page scratch_;
  unsigned channels_{};

  [[nodiscard]] auto at(unsigned index, unsigned channel) const noexcept -> page
  {
    auto const offset = (index * channels_) + channel;
    return scratch_.subspan(offset * sizeof(std::uint64_t), sizeof(std::uint64_t));
  }

  [[nodiscard]] auto read(unsigned index, unsigned channel) const noexcept -> std::int64_t
  {
    auto const raw = support::read_le<std::uint64_t>(at(index, channel).first<sizeof(std::uint64_t)>());
    return std::bit_cast<std::int64_t>(raw);
  }

  // NOLINTNEXTLINE(bugprone-easily-swappable-parameters) Interleaved index and signed sample.
  void write(unsigned index, unsigned channel, std::int64_t sample) const noexcept
  {
    auto const raw = support::write_le(static_cast<std::uint64_t>(sample));
    std::ranges::copy(raw, at(index, channel).begin());
  }
};
}// namespace dacoexec::detail::flac
#endif
