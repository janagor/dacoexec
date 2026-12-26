//! An independent PPM model and range stream per DPP1 frame.
#ifndef DACOEXEC_PPM_PAYLOAD_HPP
#define DACOEXEC_PPM_PAYLOAD_HPP

#include <cstddef>
#include <cstdint>
#include <dacoexec/detail/arithmetic/range/encoder.hpp>
#include <dacoexec/detail/ppm/model.hpp>
#include <span>
#include <vector>

namespace dacoexec::detail::ppm {
static_assert(threshold + alphabet <= arithmetic::range_max_total);

[[nodiscard]] inline auto encode_payload(std::span<std::byte const> input) -> std::vector<std::byte>
{
  probabilities model;
  arithmetic::range_encoder encoder;
  for (auto value : input) {
    auto const symbol = std::to_integer<std::uint8_t>(value);
    model.encode(symbol, encoder);
  }
  return encoder.finish();
}

}// namespace dacoexec::detail::ppm
#endif// DACOEXEC_PPM_PAYLOAD_HPP
