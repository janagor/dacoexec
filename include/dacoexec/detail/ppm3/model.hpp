//! DPC1 extends the DPP1 suffix chain with a bounded table of triples.
#ifndef DACOEXEC_PPM3_MODEL_HPP
#define DACOEXEC_PPM3_MODEL_HPP

#include <cstddef>
#include <cstdint>
#include <dacoexec/detail/ppm/model.hpp>
#include <map>

namespace dacoexec::detail::ppm3 {
inline constexpr std::size_t row_limit = 16384;

template<ppm::method policy> class probabilities
{
public:
  void encode(std::uint8_t symbol, auto &encoder)
  {
    suffixes_.encode(symbol, encoder, current(), policy);
    append(symbol);
  }

  [[nodiscard]] auto decode(auto &decoder) -> std::uint8_t
  {
    auto const symbol = suffixes_.decode(decoder, current(), policy);
    append(symbol);
    return symbol;
  }

  [[nodiscard]] auto triple_count() const noexcept -> std::size_t { return triples_.size(); }

private:
  // Allocate in first-observation order. A fresh row is empty during the walk
  // and learns the byte together with every shorter suffix afterwards.
  auto current() -> ppm::context *
  {
    if (length_ < 3) { return nullptr; }
    if (triples_.size() < row_limit) { return &triples_[history_]; }
    auto const match = triples_.find(history_);
    return match == triples_.end() ? nullptr : &match->second;
  }

  void append(std::uint8_t symbol) noexcept
  {
    constexpr unsigned byte_bits = 8;
    constexpr std::uint32_t triple_mask = 0xFFFFFFU;
    history_ = ((history_ << byte_bits) | symbol) & triple_mask;
    if (length_ < 3) { ++length_; }
  }

  ppm::probabilities suffixes_;
  std::map<std::uint32_t, ppm::context> triples_;
  std::uint32_t history_ = 0;
  unsigned length_ = 0;
};
}// namespace dacoexec::detail::ppm3
#endif// DACOEXEC_PPM3_MODEL_HPP
