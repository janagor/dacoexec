//! DAC1 dispatch is local to a frame. RAW bypasses every entropy model.
#ifndef DACOEXEC_ARITHMETIC_INPUT_FRAME_HPP
#define DACOEXEC_ARITHMETIC_INPUT_FRAME_HPP
#include <array>
#include <cstddef>
#include <cstdint>
#include <dacoexec/detail/arithmetic/binary/code.hpp>
#include <dacoexec/detail/arithmetic/binary/context/model.hpp>
#include <dacoexec/detail/arithmetic/binary/parameters.hpp>
#include <dacoexec/detail/arithmetic/range/adaptive/fenwick_model.hpp>
#include <dacoexec/detail/arithmetic/range/adaptive/model_common.hpp>
#include <dacoexec/detail/arithmetic/range/code.hpp>
#include <dacoexec/detail/arithmetic/range/parameters.hpp>
#include <dacoexec/detail/codec/count.hpp>
#include <dacoexec/detail/codec/frame_decoder.hpp>
#include <dacoexec/detail/codec/input_frame.hpp>
#include <dacoexec/detail/codec/native_decoder.hpp>
#include <dacoexec/detail/codec/native_fields.hpp>
#include <dacoexec/detail/codec/step.hpp>
#include <dacoexec/detail/model/entropy_table.hpp>
#include <dacoexec/detail/support/byte.hpp>
#include <dacoexec/detail/support/endian.hpp>
#include <dacoexec/result.hpp>
#include <optional>
#include <span>

namespace dacoexec::detail::arithmetic {
inline constexpr auto signature = codec::native_magic<std::array{ 'D', 'A', 'C', '1' }>;
inline constexpr auto binary_bytes = binary_state_bits / support::bits_per_byte;
inline constexpr std::array<std::size_t, 4> minima{ range_flush_bytes, range_flush_bytes, binary_bytes, binary_bytes };
using codec::native_kind;

constexpr auto layout(native_kind kind) noexcept -> model::model_layout
{
  if (kind == native_kind::compressed) { return model::model_layout::sparse; }
  return kind == native_kind::third ? model::model_layout::binary : model::model_layout::none;
}

struct packed_body;
using input_frame = codec::input_frame<packed_body>;

struct packed_body
{
  // Do not value-initialize the storage of unselected models.
  // NOLINTNEXTLINE(hicpp-use-equals-default,modernize-use-equals-default)
  packed_body() noexcept {}

  model::metadata_reader metadata_{};
  std::optional<model::entropy_table> table_;
  std::optional<fenwick_adaptive_model> adaptive_;
  std::optional<context_model> contexts_;
  binary_model fixed_{};
  range_code range_{};
  binary_code binary_{};
  bool binary_mode_ = false;
  bool ready_ = false;
  bool finished_ = false;
  std::uint64_t start_ = 0;
  unsigned buffer_ = 0;
  unsigned available_ = 0;
  unsigned partial_ = 0;
  unsigned bits_ = 0;

  [[nodiscard]] auto missing_field(native_kind kind) const noexcept -> field
  { return !ready_ && layout(kind) != model::model_layout::none ? field::normalized_counts : field::body; }

  [[nodiscard]] auto pending() const noexcept -> bool
  { return ready_ && !finished_ && (binary_mode_ ? (available_ != 0 || !binary_.needs_bit()) : !range_.needs_byte()); }

  auto prepare(input_frame const &frame, codec::step_io &pages) noexcept -> result<void>
  {
    auto const kind = frame.header_.kind_;
    auto const read = metadata_.read(pages, layout(kind), frame.body_start_);
    if (auto const *error = read.error_if()) { return result<void>::fail(*error); }
    if (!*read.value_if()) { return result<void>::success(); }
    start_ = pages.state_.progress_.bit_offset_;
    ready_ = true;
    if (kind == native_kind::compressed) { return table_.emplace().parse(metadata_.bytes(), frame.body_start_); }
    if (kind == native_kind::alternate) {
      adaptive_.emplace();
      return result<void>::success();
    }
    binary_mode_ = true;
    if (kind == native_kind::fourth) {
      contexts_.emplace();
    } else {
      auto const bytes = metadata_.bytes();
      fixed_ = { .zero_frequency_ = 1U + support::read_u16_le(bytes.first<2>()),
        .one_frequency_ = 1U + support::read_u16_le(bytes.last<2>()) };
      if (!fixed_.valid()) {
        return result<void>::fail({ errc::invalid_frame, field::normalized_counts, frame.body_start_ });
      }
    }
    return result<void>::success();
  }

  auto select_symbol(input_frame &frame, std::span<std::byte> plain) noexcept -> result<void>
  {
    if (!table_ && !adaptive_) { return result<void>::fail({ errc::invalid_state, field::body, start_ }); }
    auto const slot = range_.cumulative(table_ ? table_->total() : adaptive_->total(), { start_ });
    if (auto const *error = slot.error_if()) { return result<void>::fail(*error); }
    auto const symbol = table_ ? table_->symbol_at(*slot.value_if()) : adaptive_->find_symbol(*slot.value_if());
    auto const interval = table_ ? adaptive_interval{ .cumulative_ = table_->cumulative_.at(symbol),
      .frequency_ = table_->frequencies_.at(symbol),
      .total_ = table_->total() }
                                 : adaptive_->interval_for(symbol);
    auto const accepted = range_.select(interval.cumulative_, interval.frequency_, interval.total_, { start_ });
    if (!accepted.has_value()) { return accepted; }
    plain.subspan(frame.produced_++).front() = static_cast<std::byte>(symbol);
    if (adaptive_) { adaptive_->update(symbol); }
    return result<void>::success();
  }

  auto range_byte(input_frame &frame, codec::step_io &pages, std::span<std::byte> plain) noexcept -> result<void>
  {
    auto const &offset = pages.state_.progress_.bit_offset_;
    if (range_.needs_byte()) {
      auto const byte = pages.input_.front();
      auto const taken = pages.consume(1);
      if (!taken.has_value()) { return taken; }
      --frame.left_;
      auto const accepted = range_.feed(byte, start_);
      if (!accepted.has_value()) { return accepted; }
    } else {
      auto const selected = select_symbol(frame, plain);
      if (!selected.has_value()) { return selected; }
    }
    if (range_.needs_byte() && frame.left_ == 0) {
      return result<void>::fail({ errc::invalid_payload, field::body, offset });
    }
    if (!range_.needs_byte() && frame.produced_ == plain.size()) {
      finished_ = true;
      return range_.finish(frame.left_, { frame.left_ == 0 ? start_ : offset });
    }
    return result<void>::success();
  }

  auto finish_binary(input_frame const &frame, std::uint64_t &offset) noexcept -> result<void>
  {
    if (!binary_.terminal()) { return result<void>::fail({ errc::invalid_payload, field::body, start_ }); }
    if ((buffer_ & ((1U << available_) - 1U)) != 0) {
      return result<void>::fail({ errc::invalid_payload, field::padding, offset });
    }
    auto const aligned = codec::advance_count(offset, available_, field::input);
    if (!aligned.has_value()) { return aligned; }
    if (frame.left_ != 0) { return result<void>::fail({ errc::invalid_payload, field::body, offset }); }
    finished_ = true;
    return result<void>::success();
  }

  auto select_bit(input_frame &frame, std::span<std::byte> plain) noexcept -> result<void>
  {
    auto const bit = binary_.select(contexts_ ? contexts_->probabilities() : fixed_, start_);
    if (auto const *error = bit.error_if()) { return result<void>::fail(*error); }
    if (contexts_) { contexts_->update(*bit.value_if()); }
    partial_ = (partial_ << 1U) | static_cast<unsigned>(*bit.value_if());
    if (++bits_ == support::bits_per_byte) {
      plain.subspan(frame.produced_++).front() = static_cast<std::byte>(partial_);
      bits_ = 0;
      partial_ = 0;
    }
    return result<void>::success();
  }

  // Consume at most one wire byte and reconstruct at most one plaintext byte.
  auto binary_byte(input_frame &frame, codec::step_io &pages, std::span<std::byte> plain) noexcept -> result<void>
  {
    auto &offset = pages.state_.progress_.bit_offset_;
    if (binary_.needs_bit() && available_ == 0) {
      buffer_ = std::to_integer<unsigned>(pages.input_.front());
      auto const taken = pages.consume(1, false);
      if (!taken.has_value()) { return taken; }
      --frame.left_;
      available_ = support::bits_per_byte;
    }
    auto const before = frame.produced_;
    for (;;) {
      if (binary_.needs_bit()) {
        if (available_ == 0) {
          if (frame.left_ == 0) { return result<void>::fail({ errc::invalid_payload, field::body, offset }); }
          return result<void>::success();
        }
        auto const moved = codec::advance_count(offset, 1, field::input);
        if (!moved.has_value()) { return moved; }
        binary_.feed(((buffer_ >> --available_) & 1U) != 0);
      } else if (frame.produced_ == plain.size()) {
        return finish_binary(frame, offset);
      } else if (frame.produced_ != before) {
        return result<void>::success();
      } else {
        auto const selected = select_bit(frame, plain);
        if (!selected.has_value()) { return selected; }
      }
    }
  }

  auto expand(input_frame &frame, codec::step_io &pages, std::span<std::byte> plain) noexcept -> result<void>
  {
    if (!ready_) {
      auto const prepared = prepare(frame, pages);
      if (!prepared.has_value() || pages.input_.empty()) { return prepared; }
    }
    return binary_mode_ ? binary_byte(frame, pages, plain) : range_byte(frame, pages, plain);
  }
};

using input_decoder = codec::frame_decoder<input_frame, signature, codec::native_limits, minima>;
}// namespace dacoexec::detail::arithmetic
#endif
