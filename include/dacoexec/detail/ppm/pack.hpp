//! Share suffix updates, escape exclusions and the range byte writer.
#ifndef DACOEXEC_PPM_PACK_HPP
#define DACOEXEC_PPM_PACK_HPP
#include <cstddef>
#include <cstdint>
#include <dacoexec/detail/arithmetic/range/candidate.hpp>
#include <dacoexec/detail/arithmetic/range/input_frame.hpp>
#include <dacoexec/detail/codec/native_fields.hpp>
#include <dacoexec/detail/ppm/distribution.hpp>
#include <dacoexec/detail/ppm/input_frame.hpp>
#include <dacoexec/result.hpp>
#include <span>

namespace dacoexec::detail::ppm {
template<class Extension> struct suffix_output : suffix_model<Extension>
{
  [[nodiscard]] static constexpr auto output_bytes(std::size_t count, codec::native_kind /*kind*/) noexcept
    -> std::size_t
  { return suffix_model<Extension>::bytes(count); }

  auto
    encode(std::uint8_t symbol, auto &writer, std::span<std::byte> storage, std::size_t size, codec::native_kind kind)
      -> result<void>
  {
    for (;;) {
      auto const part =
        this->advance(storage, size, kind, 0, [&](distribution const &values) -> arithmetic::interval_result {
          auto const choice = values.for_symbol(symbol);
          auto const status = writer.encode(choice.cumulative_, choice.frequency_, choice.total_);
          if (auto const *error = status.error_if()) { return arithmetic::interval_result::fail(*error); }
          return arithmetic::interval_result::success(choice.symbol_);
        });
      if (auto const *error = part.error_if()) { return result<void>::fail(*error); }
      if (*part.value_if()) { return result<void>::success(); }
    }
  }
};

using candidate = arithmetic::range_candidate<suffix_output<pair_history>>;
}// namespace dacoexec::detail::ppm
#endif
