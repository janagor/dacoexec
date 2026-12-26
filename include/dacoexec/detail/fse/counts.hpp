//! Standalone FSE normalized count header, packed least-significant bit first.
#ifndef DACOEXEC_FSE_COUNTS_HPP
#define DACOEXEC_FSE_COUNTS_HPP

#include <bit>
#include <cstddef>
#include <cstdint>
#include <dacoexec/detail/fse/count_reader.hpp>
#include <dacoexec/detail/model/frequency.hpp>
#include <dacoexec/detail/model/frequency_model.hpp>
#include <dacoexec/error.hpp>
#include <functional>
#include <span>
#include <vector>

namespace dacoexec::detail::fse {
[[noreturn]] inline void invalid() { throw exception(errc::invalid_payload, "Invalid FSE payload"); }

// Fields never exceed 13 bits and at most seven bits carry to the next field.
class bit_writer
{
public:
  explicit bit_writer(std::vector<std::byte> &bytes) : bytes_(bytes) {}

  void put(unsigned value, unsigned width)
  {
    buffer_ |= (value & ((1U << width) - 1)) << pending_;
    pending_ += width;
    while (pending_ >= octet) {
      bytes_.get().push_back(static_cast<std::byte>(buffer_));
      buffer_ >>= octet;
      pending_ -= octet;
    }
  }

  void finish()
  {
    if (pending_ != 0) { put(0, octet - pending_); }
  }

private:
  std::reference_wrapper<std::vector<std::byte>> bytes_;
  unsigned buffer_ = 0;
  unsigned pending_ = 0;
};

[[nodiscard]] inline auto normalize(model::frequency_table const &histogram) -> distribution
{
  distribution result;
  auto const normalized = model::make_model(histogram, encoder_log);
  for (std::size_t symbol = 0; symbol < histogram.size(); ++symbol) {
    result.counts_.at(symbol) = static_cast<int>(normalized.frequencies().at(symbol));
  }
  return result;
}

inline void write_counts(std::vector<std::byte> &out, distribution const &freq)
{
  if (!freq.valid()) { invalid(); }
  bit_writer writer(out);
  writer.put(freq.log_ - min_log, log_bits);
  auto remaining = freq.size();
  std::size_t symbol = 0;
  while (remaining > 0) {
    count_code const code(remaining);
    int const count = freq.counts_.at(symbol++);
    auto const value = static_cast<unsigned>(count + 1);
    writer.put(value < code.threshold_ ? value : value + code.cutoff_, code.width_ + (value >= code.cutoff_ ? 1U : 0U));
    remaining -= count == -1 ? 1U : static_cast<unsigned>(count);
    if (count == 0) {
      auto const start = symbol;
      while (freq.counts_.at(symbol) == 0) { ++symbol; }
      auto run = symbol - start;
      while (run >= run_group) {
        writer.put(run_group, 2);
        run -= run_group;
      }
      writer.put(static_cast<unsigned>(run), 2);
    }
  }
  writer.finish();
}

[[nodiscard]] inline auto read_counts(std::span<std::byte const> &input) -> distribution
{
  distribution freq;
  std::uint64_t position = 0;
  auto const parsed = parse_counts(input, freq, position);
  if (!parsed.has_value()) { invalid(); }
  input = input.subspan(*parsed.value_if());
  return freq;
}
}// namespace dacoexec::detail::fse
#endif// DACOEXEC_FSE_COUNTS_HPP
