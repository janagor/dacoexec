//! LZMA1 and LZMA2 probability layout, properties and repeat history.
#ifndef DACOEXEC_DETAIL_LZMA_MODEL_HPP
#define DACOEXEC_DETAIL_LZMA_MODEL_HPP
#include <dacoexec/detail/lz/history.hpp>
#include <dacoexec/detail/support/endian.hpp>
#include <limits>
#include <optional>

namespace dacoexec::lzma {
struct properties
{
  std::uint32_t dictionary_size_ = 8U << 20U;
  unsigned lc_ = 3;
  unsigned lp_ = 0;
  unsigned pb_ = 2;
};

struct raw_stream
{
  properties properties_{};
  std::optional<std::uint64_t> size_ = std::nullopt;
};

enum class end_marker : std::uint8_t { automatic, required, forbidden };

struct limits
{
  std::uint64_t max_output_bytes_ = std::numeric_limits<std::uint64_t>::max();
  std::uint64_t max_input_bytes_ = std::numeric_limits<std::uint64_t>::max();
  std::size_t max_dictionary_bytes_ = properties{}.dictionary_size_;
  unsigned max_context_bits_ = 4;
  std::optional<raw_stream> raw_ = std::nullopt;
  end_marker marker_ = end_marker::automatic;
};
}// namespace dacoexec::lzma

namespace dacoexec::detail::lzma {
using dacoexec::lzma::properties;
using bytes = std::span<std::byte const>;
using status = result<void>;
// NOLINTBEGIN(cppcoreguidelines-avoid-magic-numbers,readability-magic-numbers) LZMA field and probability layout.
inline constexpr unsigned octet = 8;
inline constexpr unsigned max_context = 12;
inline constexpr unsigned minimum_dictionary = 4096;
inline constexpr std::size_t header_size = 13;
inline constexpr std::size_t range_header = 5;
inline constexpr std::uint64_t unknown = std::numeric_limits<std::uint64_t>::max();
inline constexpr std::uint32_t end_distance = std::numeric_limits<std::uint32_t>::max();
inline constexpr unsigned max_length = 273;

constexpr auto valid(properties props) noexcept -> bool
{ return props.lc_ <= 8 && props.lp_ <= 4 && props.pb_ <= 4 && props.dictionary_size_ >= minimum_dictionary; }

constexpr auto pack(properties props) noexcept -> std::byte
{ return static_cast<std::byte>((((props.pb_ * 5) + props.lp_) * 9) + props.lc_); }

constexpr auto unpack(std::byte value, std::uint32_t dictionary) noexcept -> properties
{
  auto const packed = std::to_integer<unsigned>(value);
  return { .dictionary_size_ = std::max(dictionary, minimum_dictionary),
    .lc_ = packed % 9,
    .lp_ = packed / 9 % 5,
    .pb_ = packed / 45 };
}

// One independent LZMA decision tree per context. Use byte-aligned caller
// storage for all probabilities, including the 768-node literal contexts.
inline constexpr unsigned is_match = 0;
inline constexpr unsigned is_rep = 192;
inline constexpr unsigned rep_g0 = 204;
inline constexpr unsigned rep_g1 = 216;
inline constexpr unsigned rep_g2 = 228;
inline constexpr unsigned rep_short = 240;
inline constexpr unsigned slot_tree = 432;
inline constexpr unsigned special_tree = 688;
inline constexpr unsigned align_tree = 802;
inline constexpr unsigned match_lengths = 818;
inline constexpr unsigned rep_lengths = 1332;
inline constexpr unsigned literals = 1846;
inline constexpr unsigned literal_stride = 768;
inline constexpr unsigned total = 2048;
inline constexpr unsigned move_bits = 5;
inline constexpr unsigned precision = 11;
inline constexpr std::uint32_t top = 1U << 24U;

constexpr auto probability_bytes(unsigned bits) noexcept -> std::size_t
{ return sizeof(std::uint16_t) * (literals + (literal_stride << bits)); }

struct probabilities
{
  std::span<std::byte> bytes_;

  [[nodiscard]] auto read(unsigned index) const noexcept -> unsigned
  { return support::read_u16_le(bytes_.subspan(sizeof(std::uint16_t) * index).first<2>()); }

  struct change
  {
    unsigned index_{};
    std::uint16_t value_{};
  };

  void set(change item) const noexcept
  {
    auto const [index, value] = item;
    auto const encoded = support::write_u16_le(value);
    std::ranges::copy(encoded, bytes_.subspan(sizeof(std::uint16_t) * index).begin());
  }

  void initialize(std::size_t first, std::size_t count) const noexcept
  {
    for (auto offset = first; offset < first + count; offset += 2) {
      set({ .index_ = static_cast<unsigned>(offset / 2), .value_ = total / 2 });
    }
  }
};

constexpr auto update(unsigned value, bool one) noexcept -> std::uint16_t
{ return static_cast<std::uint16_t>(one ? value - (value >> move_bits) : value + ((total - value) >> move_bits)); }

struct context
{
  std::array<std::uint32_t, 4> recent_{ 1, 1, 1, 1 };
  unsigned state_{};

  [[nodiscard]] auto index(std::uint32_t distance) const noexcept -> unsigned
  {
    for (unsigned i = 0; i < recent_.size(); ++i) {
      if (recent_.at(i) == distance) { return i; }
    }
    return 4;
  }

  void promote(unsigned index) noexcept
  {
    auto const distance = recent_.at(index);
    for (auto i = index; i != 0; --i) { recent_.at(i) = recent_.at(i - 1); }
    recent_.front() = distance;
  }

  void literal() noexcept
  {
    if (state_ < 4) {
      state_ = 0;
    } else {
      state_ -= state_ < 10 ? 3U : 6U;
    }
  }

  void repeat(bool single) noexcept
  {
    auto const after_literal = single ? 9U : 8U;
    state_ = state_ < 7 ? after_literal : 11U;
  }

  void match() noexcept { state_ = state_ < 7 ? 7U : 10U; }
};

struct model
{
  properties props_{};
  probabilities probabilities_{};
  context state_{};
  lz::history history_{};
  unsigned position_{};

  void reset_dictionary(std::span<std::byte> ring) noexcept
  {
    history_.reset(ring);
    position_ = 0;
  }

  void reset_state(properties props, std::span<std::byte> table) noexcept
  {
    props_ = props;
    probabilities_.bytes_ = table.first(probability_bytes(props.lc_ + props.lp_));
    state_ = {};
  }

  void push(std::byte value) noexcept
  {
    history_.push(value);
    ++position_;
  }

  [[nodiscard]] auto position_state() const noexcept -> unsigned { return position_ & ((1U << props_.pb_) - 1); }

  [[nodiscard]] auto literal_base() const noexcept -> unsigned
  {
    auto const previous = history_.available() == 0 ? 0U : std::to_integer<unsigned>(history_.behind(1));
    auto const low = position_ & ((1U << props_.lp_) - 1);
    auto const group = (low << props_.lc_) + (previous >> (octet - props_.lc_));
    return literals + (literal_stride * group);
  }
};

struct command
{
  std::byte literal_{};
  unsigned length_ = 1;
  std::uint32_t distance_{};
  bool marker_{};

  // The caller supplies a nonempty prefix of the remaining command.
  auto emit(model &state, std::span<std::byte> part) noexcept -> status
  {
    if (distance_ == 0) {
      part.front() = literal_;
      state.push(literal_);
    } else {
      auto const copied = state.history_.copy(distance_, part);
      if (!copied.has_value()) { return copied; }
      state.position_ += static_cast<unsigned>(part.size());
    }
    length_ -= static_cast<unsigned>(part.size());
    return status::success();
  }
};

// NOLINTEND(cppcoreguidelines-avoid-magic-numbers,readability-magic-numbers)
}// namespace dacoexec::detail::lzma
#endif
