//! Single-profile native frames choose RAW on a tie. A candidate may stop
//! when the remaining capacity cannot encode another complete field.
#ifndef DACOEXEC_CODEC_NATIVE_CANDIDATE_HPP
#define DACOEXEC_CODEC_NATIVE_CANDIDATE_HPP
#include <cstddef>
#include <dacoexec/detail/codec/native_fields.hpp>
#include <dacoexec/errc.hpp>
#include <dacoexec/result.hpp>
#include <span>
#include <vector>

namespace dacoexec::detail::codec {
inline constexpr std::size_t native_default_block = 1U << 20U;

template<auto pack> struct native_candidate
{
  std::vector<std::byte> payload_;

  [[nodiscard]] static auto metadata() noexcept -> std::span<std::byte const> { return {}; }

  auto build(std::span<std::byte const> plain) -> result<native_kind>
  {
    using outcome = result<native_kind>;
    payload_.clear();
    if (plain.empty() || plain.size() > native_max_frame) {
      return outcome::fail({ errc::invalid_argument, field::plain_size });
    }
    payload_.resize(plain.size() - 1);
    auto const size = pack(plain, std::span(payload_));
    if (size > payload_.size()) { return outcome::fail({ errc::invalid_state, field::payload_size }); }
    payload_.resize(size);
    return outcome::success(size == 0 ? native_kind::raw : native_kind::compressed);
  }
};
}// namespace dacoexec::detail::codec
#endif
