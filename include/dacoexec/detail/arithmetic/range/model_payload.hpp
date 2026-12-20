//! One fresh model and one exact range stream per native frame.
#ifndef DACOEXEC_ARITHMETIC_RANGE_MODEL_PAYLOAD_HPP
#define DACOEXEC_ARITHMETIC_RANGE_MODEL_PAYLOAD_HPP

#include <cstddef>
#include <cstdint>
#include <dacoexec/detail/arithmetic/range/decoder.hpp>
#include <dacoexec/detail/arithmetic/range/encoder.hpp>
#include <span>
#include <vector>

namespace dacoexec::detail::arithmetic {
template<class Model> [[nodiscard]] auto encode_model(std::span<std::byte const> input) -> std::vector<std::byte>
{
  Model model;
  range_encoder encoder;
  for (auto value : input) { model.encode(std::to_integer<std::uint8_t>(value), encoder); }
  return encoder.finish();
}

template<class Model>
[[nodiscard]] auto decode_model(std::span<std::byte const> input, std::size_t size) -> std::vector<std::byte>
{
  range_decoder decoder(input);
  Model model;
  std::vector<std::byte> output;
  output.reserve(size);
  for (std::size_t i = 0; i < size; ++i) { output.push_back(static_cast<std::byte>(model.decode(decoder))); }
  decoder.finish();
  return output;
}
}// namespace dacoexec::detail::arithmetic
#endif// DACOEXEC_ARITHMETIC_RANGE_MODEL_PAYLOAD_HPP
