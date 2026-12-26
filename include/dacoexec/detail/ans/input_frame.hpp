//! DAN1 per-frame dispatch. Compressed profiles share the sparse model.
#ifndef DACOEXEC_ANS_INPUT_FRAME_HPP
#define DACOEXEC_ANS_INPUT_FRAME_HPP
#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <dacoexec/detail/ans/rans/reader.hpp>
#include <dacoexec/detail/ans/tans/reader.hpp>
#include <dacoexec/detail/codec/frame_decoder.hpp>
#include <dacoexec/detail/codec/input_frame.hpp>
#include <dacoexec/detail/codec/native_decoder.hpp>
#include <dacoexec/detail/codec/native_fields.hpp>
#include <dacoexec/detail/codec/step.hpp>
#include <dacoexec/detail/model/entropy_table.hpp>
#include <dacoexec/result.hpp>
#include <optional>
#include <span>

namespace dacoexec::detail::ans {
inline constexpr auto signature = codec::native_magic<std::array{ 'D', 'A', 'N', '1' }>;
inline constexpr std::array<std::size_t, 3> minima{ rans::state_bytes,
  tans::payload_prefix_size,
  rans::interleaved_lanes * rans::state_bytes };
using codec::native_kind;

constexpr auto layout(native_kind kind) noexcept -> model::model_layout
{ return kind == native_kind::raw ? model::model_layout::none : model::model_layout::sparse; }
struct packed_body;
using input_frame = codec::input_frame<packed_body>;

struct packed_body
{
  // Leave the unselected tANS rows untouched for rANS frames.
  // NOLINTNEXTLINE(hicpp-use-equals-default,modernize-use-equals-default)
  packed_body() noexcept {}

  model::metadata_reader metadata_{};
  model::entropy_table table_{};
  std::optional<tans::transitions> rows_;
  rans::reader lanes_{};
  tans::reader bits_{};
  std::array<std::byte, minima.back()> prefix_{};
  std::size_t used_ = 0;
  std::uint64_t start_ = 0;
  bool ready_ = false;
  bool finished_ = false;

  [[nodiscard]] auto missing_field(native_kind /*kind*/) const noexcept -> field
  {
    if (table_.precision_ == 0) { return field::normalized_counts; }
    if (ready_) { return field::body; }
    return rows_ && used_ >= rans::state_bytes ? field::payload_size : field::entropy_state;
  }

  [[nodiscard]] auto pending() const noexcept -> bool
  { return ready_ && !finished_ && !(rows_ ? bits_.needs_byte(*rows_) : lanes_.needs_byte()); }

  auto prepare(input_frame &frame, codec::step_io &pages) noexcept -> result<void>
  {
    auto const kind = frame.header_.kind_;
    if (table_.precision_ == 0) {
      auto const read = metadata_.read(pages, layout(kind), frame.body_start_);
      if (auto const *error = read.error_if()) { return result<void>::fail(*error); }
      if (!*read.value_if()) { return result<void>::success(); }
      auto const model_status = table_.parse(metadata_.bytes(), frame.body_start_);
      if (!model_status.has_value()) { return model_status; }
      if (kind == native_kind::alternate) {
        auto const built = rows_.emplace().build(table_, frame.body_start_);
        if (!built.has_value()) { return built; }
      }
      start_ = pages.state_.progress_.bit_offset_;
    }

    // The header check has already reserved the complete fixed prefix in P.
    auto const size = minima.at(static_cast<std::size_t>(kind) - 1);
    auto const count = std::min(size - used_, pages.input_.size());
    auto const bytes = pages.input_.first(count);
    auto const moved = pages.consume(count);
    if (!moved.has_value()) { return moved; }
    std::ranges::copy(bytes, std::span(prefix_).subspan(used_).begin());
    used_ += count;
    frame.left_ -= count;
    if (used_ != size) { return result<void>::success(); }
    ready_ = true;
    auto const prefix = std::span(prefix_);
    if (rows_) { return bits_.start(prefix.first<tans::payload_prefix_size>(), frame.left_, table_.total(), start_); }
    return lanes_.start(prefix.first(size), frame.header_.uncompressed_size_, start_);
  }

  auto expand(input_frame &frame, codec::step_io &pages, std::span<std::byte> plain) noexcept -> result<void>
  {
    if (!ready_) { return prepare(frame, pages); }
    auto &offset = pages.state_.progress_.bit_offset_;
    if (!pending()) {
      auto const value = pages.input_.front();
      auto const moved = pages.consume(1, !rows_);
      if (!moved.has_value()) { return moved; }
      --frame.left_;
      if (rows_) {
        bits_.feed(value);
      } else {
        lanes_.feed(value);
      }
    } else if (rows_) {
      auto const selected = bits_.select(*rows_, offset);
      if (auto const *error = selected.error_if()) { return result<void>::fail(*error); }
      plain.subspan(frame.produced_++).front() = *selected.value_if();
    } else {
      auto const value = lanes_.select(frame.produced_, table_);
      plain.subspan(frame.produced_++).front() = value;
    }
    // rANS must normalize the last symbol even if the output is full.
    if (frame.produced_ == plain.size() && (rows_ || !lanes_.needs_byte())) {
      finished_ = true;
      if (rows_) { return bits_.finish(start_, offset); }
      if (frame.left_ != 0) { return result<void>::fail({ errc::invalid_payload, field::body, offset }); }
      return lanes_.finish(start_);
    }
    if (frame.left_ == 0 && !pending()) { return result<void>::fail({ errc::invalid_payload, field::body, offset }); }
    return result<void>::success();
  }
};

using input_decoder = codec::frame_decoder<input_frame, signature, codec::native_limits, minima>;
}// namespace dacoexec::detail::ans
#endif
