//! D781 pairs and the optional terminal prefix.
#ifndef DACOEXEC_LZ78_INPUT_FRAME_HPP
#define DACOEXEC_LZ78_INPUT_FRAME_HPP
#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <dacoexec/detail/codec/input_frame.hpp>
#include <dacoexec/detail/codec/native_decoder.hpp>
#include <dacoexec/detail/codec/native_fields.hpp>
#include <dacoexec/detail/codec/step.hpp>
#include <dacoexec/detail/lz78/input_dictionary.hpp>
#include <dacoexec/detail/support/endian.hpp>
#include <dacoexec/errc.hpp>
#include <dacoexec/result.hpp>
#include <optional>
#include <span>

namespace dacoexec::detail::lz78 {
struct packed_body
{
  // The frame's optional value-initializes this object. A user-provided
  // constructor lets the dictionary initialize only its live entries.
  // NOLINTNEXTLINE(hicpp-use-equals-default,modernize-use-equals-default)
  packed_body() noexcept {}

  input_dictionary dictionary_;
  std::array<std::byte, sizeof(std::uint16_t)> index_{};
  std::size_t filled_ = 0;
  std::uint64_t position_ = 0;
  expansion copy_{};
  std::optional<std::byte> suffix_;

  [[nodiscard]] auto pending() const noexcept -> bool { return copy_.count_ != 0 || suffix_.has_value(); }

  [[nodiscard]] auto missing_field() const noexcept -> field
  { return filled_ == index_.size() ? field::body : field::dictionary; }

  void slice(std::span<std::byte> scratch, std::size_t &produced) noexcept
  {
    auto const size = std::min(copy_.count_, codec::step_slice);
    std::ranges::copy(scratch.subspan(copy_.start_, size), scratch.subspan(produced).begin());
    copy_.start_ += size;
    copy_.count_ -= size;
    produced += size;
    if (suffix_ && size < codec::step_slice) {
      scratch.subspan(produced++).front() = *suffix_;
      suffix_.reset();
    }
  }

  auto expand(codec::input_frame<packed_body> &frame, codec::step_io &pages, std::span<std::byte> scratch) noexcept
    -> result<void>
  {
    if (!pending()) {
      auto const position = pages.state_.progress_.bit_offset_;
      auto const value = pages.input_.front();
      auto const moved = pages.consume(1);
      if (!moved.has_value()) { return moved; }
      --frame.left_;
      if (filled_ != index_.size()) {
        if (filled_ == 0) { position_ = position; }
        std::span(index_).subspan(filled_++).front() = value;
        if (frame.left_ != 0) { return result<void>::success(); }
        if (filled_ != index_.size()) {
          return result<void>::fail({ errc::invalid_payload, field::dictionary, pages.state_.progress_.bit_offset_ });
        }
      } else {
        suffix_ = value;
      }
      auto const prepared = dictionary_.prepare(support::read_u16_le(index_),
        suffix_,
        position_,
        scratch.first(frame.produced_),
        scratch.size() - frame.produced_);
      if (auto const *error = prepared.error_if()) { return result<void>::fail(*error); }
      copy_ = *prepared.value_if();
      filled_ = 0;
    }
    slice(scratch, frame.produced_);
    return result<void>::success();
  }
};

inline constexpr auto signature = codec::native_magic<std::array{ 'D', '7', '8', '1' }>;
using input_decoder = codec::native_decoder<packed_body, signature>;
}// namespace dacoexec::detail::lz78
#endif
