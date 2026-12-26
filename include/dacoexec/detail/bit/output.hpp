//! MSB-first output with one pending byte.
#ifndef DACOEXEC_DETAIL_BIT_OUTPUT_HPP
#define DACOEXEC_DETAIL_BIT_OUTPUT_HPP
#include <algorithm>
#include <concepts>
#include <cstddef>
#include <cstdint>
#include <dacoexec/detail/bit/codeword.hpp>
#include <dacoexec/detail/support/byte.hpp>
#include <dacoexec/result.hpp>
#include <iterator>
#include <limits>
#include <span>
#include <type_traits>
#include <utility>

namespace dacoexec::detail::bit {
template<class Out>
  requires(std::output_iterator<Out, std::byte> || std::same_as<Out, std::span<std::byte>>)
class output
{
  static constexpr bool bounded = std::same_as<Out, std::span<std::byte>>;

  struct state
  {
    std::byte pending_{};
    unsigned used_ = 0;
    std::uint8_t padding_ = 0;
    bool finalized_ = false;
    bool failed_ = false;
  };

  // Retire the source before moving a possibly throwing host iterator.
  state bits_{};
  Out out_;

  static constexpr auto retired() noexcept -> state { return { .failed_ = true }; }

public:
  explicit output(Out out) noexcept(std::is_nothrow_move_constructible_v<Out>) : out_(std::move(out)) {}

  output(output const &) = delete;
  auto operator=(output const &) -> output & = delete;

  // NOLINTNEXTLINE(bugprone-exception-escape) A throwing host iterator must propagate move failures.
  output(output &&other) noexcept(std::is_nothrow_move_constructible_v<Out>)
    : bits_(std::exchange(other.bits_, retired())), out_(std::move(other.out_))
  {}

  // NOLINTNEXTLINE(bugprone-exception-escape) A throwing host iterator must propagate move failures.
  auto operator=(output &&other) noexcept(std::is_nothrow_move_assignable_v<Out>) -> output &
  {
    if (this != &other) {
      bits_ = retired();
      auto const pending = std::exchange(other.bits_, retired());
      out_ = std::move(other.out_);
      bits_ = pending;
    }
    return *this;
  }

  ~output() = default;

  [[nodiscard]] auto remaining_bytes() const noexcept -> std::size_t
    requires bounded
  { return out_.size(); }

  [[nodiscard]] auto write_bit(bool value) noexcept(bounded) -> result<void>
  { return write_bits({ static_cast<std::uint32_t>(value), 1U }); }

  [[nodiscard]] auto write_bits(bit_sequence bits) noexcept(bounded) -> result<void>
  {
    if (bits_.failed_ || bits_.finalized_) { return result<void>::fail({ errc::invalid_state, field::session }); }
    if (check_codeword(bits) != codeword_status::ok) {
      return result<void>::fail({ errc::invalid_argument, field::input });
    }
    auto [value, left] = bits;
    while (left != 0) {
      auto const space = support::bits_per_byte - bits_.used_;
      auto const chunk = std::min(space, left);
      left -= chunk;
      auto const part = (value >> left) & low_bit_mask(chunk);
      bits_.pending_ |= static_cast<std::byte>(part << (space - chunk));
      bits_.used_ += chunk;
      if (bits_.used_ == support::bits_per_byte && !emit()) {
        return result<void>::fail({ errc::capacity_exceeded, field::output });
      }
    }
    return result<void>::success();
  }

  [[nodiscard]] auto finish() noexcept(bounded) -> result<std::uint8_t>
  {
    if (bits_.failed_) { return result<std::uint8_t>::fail({ errc::invalid_state, field::session }); }
    if (bits_.used_ != 0) {
      bits_.padding_ = static_cast<std::uint8_t>(support::bits_per_byte - bits_.used_);
      if (!emit()) { return result<std::uint8_t>::fail({ errc::capacity_exceeded, field::output }); }
    }
    bits_.finalized_ = true;
    return result<std::uint8_t>::success(bits_.padding_);
  }

private:
  auto emit() noexcept(bounded) -> bool
  {
    // An exhausted span or throwing host iterator permanently retires the writer.
    bits_.failed_ = true;
    if constexpr (bounded) {
      if (out_.empty()) { return false; }
      out_.front() = bits_.pending_;
      out_ = out_.subspan(1);
    } else {
      *out_ = std::byte{ bits_.pending_ };
      ++out_;
    }
    bits_.failed_ = false;
    bits_.used_ = 0;
    bits_.pending_ = std::byte{};
    return true;
  }
};

template<std::size_t extent> output(std::span<std::byte, extent>) -> output<std::span<std::byte>>;
using bounded_output = output<std::span<std::byte>>;

// Emit the low width bits even when higher bits are nonzero.
template<class Writer>
constexpr auto write_low(Writer &writer, std::uint64_t value, unsigned width) noexcept(
  noexcept(writer.write_bits(bit_sequence{}))) -> result<void>
{
  if (width > std::numeric_limits<std::uint64_t>::digits) {
    return result<void>::fail({ errc::invalid_argument, field::limits });
  }
  while (width != 0) {
    auto const chunk = std::min(width, max_codeword_bits);
    width -= chunk;
    auto const part = static_cast<std::uint32_t>(value >> width) & low_bit_mask(chunk);
    auto const status = writer.write_bits(bit_sequence{ .value_ = part, .bit_count_ = chunk });
    if (!status.has_value()) { return status; }
  }
  return result<void>::success();
}
}// namespace dacoexec::detail::bit
#endif
