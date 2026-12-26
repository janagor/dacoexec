//! Frame-local histogram and deterministic FSE log-10 model.
#ifndef DACOEXEC_FSE_NORMALIZE_HPP
#define DACOEXEC_FSE_NORMALIZE_HPP
#include <array>
#include <cstddef>
#include <cstdint>
#include <dacoexec/detail/codec/native_fields.hpp>
#include <dacoexec/detail/fse/count_reader.hpp>
#include <dacoexec/detail/fse/table.hpp>
#include <dacoexec/detail/model/alphabet.hpp>
#include <dacoexec/detail/model/normalization.hpp>
#include <dacoexec/result.hpp>
#include <span>

namespace dacoexec::detail::fse {
// False selects RAW before any bits are written.
[[nodiscard]] inline auto normalize_block(std::span<std::byte const> plain, distribution &freq) noexcept -> result<bool>
{
  if (plain.size() > codec::native_max_frame) {
    return result<bool>::fail({ errc::invalid_argument, field::plain_size });
  }
  if (plain.size() <= lanes) { return result<bool>::success(false); }
  model::frequency_table counts{};
  for (auto value : plain) { ++counts.at(std::to_integer<unsigned>(value)); }
  if (counts.at(std::to_integer<unsigned>(plain.front())) == plain.size()) { return result<bool>::success(false); }
  std::array<std::uint32_t, model::alphabet_size> slots{};
  auto const status = model::normalize_frequencies(counts, encoder_log, slots);
  if (auto const *error = status.error_if()) { return result<bool>::fail(*error); }
  freq.log_ = encoder_log;
  for (std::size_t i = 0; i < slots.size(); ++i) { freq.counts_.at(i) = static_cast<int>(slots.at(i)); }
  return result<bool>::success(true);
}
}// namespace dacoexec::detail::fse
#endif
