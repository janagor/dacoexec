//! Shared incremental DPP1/DPC1 suffix and exclusion state.
#ifndef DACOEXEC_PPM_INPUT_FRAME_HPP
#define DACOEXEC_PPM_INPUT_FRAME_HPP
#include <array>
#include <cstddef>
#include <cstdint>
#include <dacoexec/detail/arithmetic/range/code.hpp>
#include <dacoexec/detail/arithmetic/range/input_frame.hpp>
#include <dacoexec/detail/codec/native_decoder.hpp>
#include <dacoexec/detail/codec/native_fields.hpp>
#include <dacoexec/detail/model/contexts.hpp>
#include <dacoexec/detail/ppm/distribution.hpp>
#include <dacoexec/detail/support/byte.hpp>
#include <span>

namespace dacoexec::detail::ppm {
struct pair_history
{
  [[nodiscard]] static constexpr auto bytes(std::size_t /*size*/) noexcept -> std::size_t { return 0; }

  static auto current(std::size_t /*size*/, std::span<std::byte> /*storage*/, std::uint32_t /*history*/) noexcept
    -> context *
  { return nullptr; }
};

template<class Extension> struct suffix_model
{
  using contexts = model::contexts<context>;
  contexts rows_{};
  Extension extension_{};
  suffix_cursor cursor_{};
  std::uint32_t history_ = 0;
  unsigned length_ = 0;

  [[nodiscard]] static constexpr auto bytes(std::size_t size) noexcept -> std::size_t
  { return contexts::bytes(size) + Extension::bytes(size); }

  auto advance(std::span<std::byte> storage,
    std::size_t size,
    codec::native_kind kind,
    std::uint64_t position,
    auto consume) -> arithmetic::interval_result
  {
    auto const working = storage.first(contexts::bytes(size));
    auto const recent = static_cast<std::uint8_t>(history_);
    auto const older = static_cast<std::uint8_t>(history_ >> support::bits_per_byte);
    constexpr unsigned max_order = 3;
    std::array const suffixes{
      length_ == max_order ? extension_.current(size, storage.subspan(working.size()), history_) : nullptr,
      length_ >= 2 ? &rows_.pair(size, working, older, recent) : nullptr,
      length_ != 0 ? &rows_.single(working, recent) : nullptr,
      &rows_.root_
    };
    auto const policy = kind == codec::native_kind::alternate ? method::d : method::c;
    auto const selected = cursor_.advance(suffixes, policy, position, consume);
    if (selected.has_value()) {
      if (auto symbol = *selected.value_if()) {
        for (auto *row : suffixes) {
          if (row != nullptr) { row->observe(*symbol); }
        }
        constexpr auto mask = (1U << (max_order * support::bits_per_byte)) - 1U;
        history_ = ((history_ << support::bits_per_byte) | *symbol) & mask;
        if (length_ < max_order) { ++length_; }
      }
    }
    return selected;
  }

  auto decode(arithmetic::range_code &code,
    codec::native_header const &header,
    std::span<std::byte> storage,
    std::uint64_t position) noexcept -> arithmetic::interval_result
  {
    return advance(storage,
      header.uncompressed_size_,
      header.kind_,
      position,
      [&](distribution const &values) noexcept -> arithmetic::interval_result {
        auto const slot = code.cumulative(values.total(), { position });
        if (auto const *error = slot.error_if()) { return arithmetic::interval_result::fail(*error); }
        auto const part = values.for_slot(*slot.value_if());
        auto const chosen = code.select(part.cumulative_, part.frequency_, part.total_, { position });
        if (auto const *error = chosen.error_if()) { return arithmetic::interval_result::fail(*error); }
        return arithmetic::interval_result::success(part.symbol_);
      });
  }
};

using packed_body = arithmetic::range_body<suffix_model<pair_history>>;
inline constexpr auto signature = codec::native_magic<std::array{ 'D', 'P', 'P', '1' }>;
using input_decoder = codec::native_decoder<packed_body, signature>;
}// namespace dacoexec::detail::ppm
#endif
