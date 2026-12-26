//! Standalone FSE normalized count header, packed least-significant bit first.
#ifndef DACOEXEC_FSE_COUNTS_HPP
#define DACOEXEC_FSE_COUNTS_HPP

#include <cstddef>
#include <dacoexec/detail/fse/count_reader.hpp>
#include <dacoexec/result.hpp>
#include <functional>
#include <limits>
#include <vector>

namespace dacoexec::detail::fse {
// Fields never exceed 13 bits and at most seven bits carry to the next field.
class bit_writer
{
public:
  explicit bit_writer(std::vector<std::byte> &bytes,
    std::size_t limit = std::numeric_limits<std::size_t>::max()) noexcept
    : bytes_(bytes), limit_(limit)
  {}

  [[nodiscard]] auto full() const noexcept -> bool { return bytes_.get().size() >= limit_; }

  void put(unsigned value, unsigned width)
  {
    buffer_ |= (value & ((1U << width) - 1)) << pending_;
    pending_ += width;
    while (pending_ >= octet) {
      if (!full()) { bytes_.get().push_back(static_cast<std::byte>(buffer_)); }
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
  std::size_t limit_;
  unsigned buffer_ = 0;
  unsigned pending_ = 0;
};

[[nodiscard]] inline auto write_counts(bit_writer &writer, distribution const &freq) -> result<void>
{
  if (!freq.valid()) { return result<void>::fail({ errc::invalid_argument, field::normalized_counts }); }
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
  return result<void>::success();
}

}// namespace dacoexec::detail::fse
#endif// DACOEXEC_FSE_COUNTS_HPP
