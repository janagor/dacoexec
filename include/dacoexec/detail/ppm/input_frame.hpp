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
#include <dacoexec/detail/codec/native_signatures.hpp>
#include <dacoexec/detail/model/contexts.hpp>
#include <dacoexec/detail/ppm/distribution.hpp>
#include <dacoexec/detail/ppm/state.hpp>
#include <dacoexec/detail/support/byte.hpp>
#include <span>

namespace dacoexec::detail::ppm {
template<class Extension> struct suffix_model : suffix_state<Extension>
{
  auto decode(arithmetic::range_code &code,
    codec::native_header const &header,
    std::span<std::byte> storage,
    std::uint64_t position) noexcept -> arithmetic::interval_result
  {
    return this->advance(storage,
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
using input_decoder = codec::native_decoder<packed_body, signature>;
}// namespace dacoexec::detail::ppm
#endif
