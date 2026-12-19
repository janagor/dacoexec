//! Standalone FSE normalized count header, packed least-significant bit first.
#ifndef DACOEXEC_FSE_COUNTS_HPP
#define DACOEXEC_FSE_COUNTS_HPP

#include <array>
#include <bit>
#include <cstddef>
#include <dacoexec/detail/model/frequency.hpp>
#include <dacoexec/detail/model/frequency_model.hpp>
#include <dacoexec/error.hpp>
#include <functional>
#include <span>
#include <vector>

namespace dacoexec::detail::fse {
inline constexpr unsigned min_log = 5;
inline constexpr unsigned max_log = 12;
inline constexpr unsigned encoder_log = 10;
inline constexpr unsigned octet = 8;
inline constexpr unsigned log_bits = 4;
inline constexpr unsigned run_group = 3;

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

[[nodiscard]] inline auto field(std::size_t offset, std::span<std::byte const> input, unsigned width) -> unsigned
{
  if (width == 0) { return 0; }
  auto const skip = static_cast<unsigned>(offset % octet);
  auto const start = offset / octet;
  auto const size = (skip + width + octet - 1) / octet;
  if (start > input.size() || size > input.size() - start) { invalid(); }
  unsigned bits = 0;
  unsigned shift = 0;
  for (auto value : input.subspan(start, size)) {
    bits |= std::to_integer<unsigned>(value) << shift;
    shift += octet;
  }
  return (bits >> skip) & ((1U << width) - 1);
}

struct distribution
{
  unsigned log_ = encoder_log;
  std::array<int, model::alphabet_size> counts_{};

  [[nodiscard]] auto size() const -> unsigned
  {
    if (log_ < min_log || log_ > max_log) { invalid(); }
    return 1U << log_;
  }

  void validate() const
  {
    auto remaining = size();
    unsigned active = 0;
    for (auto count : counts_) {
      if (count < -1) { invalid(); }
      auto const slots = count == -1 ? 1U : static_cast<unsigned>(count);
      if (slots > remaining) { invalid(); }
      remaining -= slots;
      if (slots != 0) { ++active; }
    }
    if (remaining != 0 || active < 2) { invalid(); }
  }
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

// Each value is count + 1 in [0, remaining + 1]. The first cutoff
// values use one fewer bit. A zero count starts a run of omitted zeros.
struct count_code
{
  explicit count_code(unsigned remaining)
    : threshold_(std::bit_floor(remaining + 1)), width_(static_cast<unsigned>(std::bit_width(threshold_)) - 1U),
      cutoff_((2 * threshold_) - remaining - 2)
  {}

  unsigned threshold_;
  unsigned width_;
  unsigned cutoff_;
};

inline void write_counts(std::vector<std::byte> &out, distribution const &freq)
{
  freq.validate();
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

// Remove only the byte-aligned count header, leaving the reverse bitstream.
[[nodiscard]] inline auto read_counts(std::span<std::byte const> &input) -> distribution
{
  std::size_t offset = 0;
  auto const read = [&](unsigned width) -> unsigned {
    auto const value = field(offset, input, width);
    offset += width;
    return value;
  };
  distribution freq{ .log_ = min_log + read(log_bits) };
  auto remaining = freq.size();
  std::size_t symbol = 0;
  while (remaining > 0) {
    if (symbol >= freq.counts_.size()) { invalid(); }
    count_code const code(remaining);
    auto value = read(code.width_);
    if (value >= code.cutoff_ && read(1) != 0) { value += code.threshold_ - code.cutoff_; }
    freq.counts_.at(symbol++) = static_cast<int>(value) - 1;
    remaining -= value == 0 ? 1 : value - 1;
    if (value == 1) {
      unsigned run = run_group;
      while (run == run_group) {
        run = read(2);
        symbol += run;
        if (symbol >= freq.counts_.size()) { invalid(); }
      }
    }
  }
  freq.validate();
  input = input.subspan((offset + octet - 1) / octet);
  return freq;
}
}// namespace dacoexec::detail::fse
#endif// DACOEXEC_FSE_COUNTS_HPP
