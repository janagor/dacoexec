//! Transactional LZMA range decoding. A partial symbol may pause at
//! any normalization byte without changing the model or taking lookahead.
#ifndef DACOEXEC_DETAIL_LZMA_RANGE_HPP
#define DACOEXEC_DETAIL_LZMA_RANGE_HPP
#include <dacoexec/detail/lzma/trees.hpp>

namespace dacoexec::detail::lzma {
struct interval
{
  std::uint32_t range_ = end_distance;
  std::uint32_t code_{};
};

struct trial
{
  interval interval_;
  probabilities table_;
  bytes prefix_;
  bytes offered_;
  bool missing_{};
  bool invalid_{};

private:
  // A command visits each probability at most once. A new match uses
  // two flags, ten length bits, six slot bits and at most five reverse
  // bits. Direct bits have no probability.
  static constexpr std::size_t max_changes = 23;
  std::array<probabilities::change, max_changes> updates_{};
  unsigned count_{};

  auto decide(std::uint32_t bound, bool direct_bit) noexcept -> bool
  {
    auto &range = interval_.range_;
    auto &code = interval_.code_;
    auto const one = code >= bound;
    range = one && !direct_bit ? range - bound : bound;
    if (one) { code -= bound; }
    if (code >= range) {
      invalid_ = true;
      return false;
    }
    if (range < top) {
      auto &source = prefix_.empty() ? offered_ : prefix_;
      if (source.empty()) {
        missing_ = true;
        return false;
      }
      range <<= octet;
      code = (code << octet) | std::to_integer<std::uint32_t>(source.front());
      source = source.subspan(1);
    }
    return one;
  }

public:
  trial(interval state, bytes prefix, probabilities table, bytes input) noexcept
    : interval_(state), table_(table), prefix_(prefix), offered_(input)
  {}

  auto bit(unsigned index, bool /*requested*/) noexcept -> bool
  {
    if (missing_ || invalid_) { return false; }
    auto const probability = table_.read(index);
    auto const one = decide((interval_.range_ >> precision) * probability, false);
    updates_.at(count_++) = { .index_ = index, .value_ = update(probability, one) };
    return one;
  }

  auto direct(bool /*requested*/) noexcept -> bool
  { return !missing_ && !invalid_ && decide(interval_.range_ >> 1U, true); }

  void commit() const noexcept
  {
    for (auto const &item : std::span(updates_).first(count_)) { table_.set(item); }
  }
};

struct range_decoder
{
  // At most 48 decisions (2 flags, 10 length, 6 slot, 30 distance).
  // Every decision normalizes with at most one byte.
  static constexpr std::size_t max_symbol = 48;
  std::array<std::byte, max_symbol> staged_{};
  std::size_t saved_{};
  interval interval_{};

  auto start(std::span<std::byte const, range_header> header, std::uint64_t position) noexcept -> status
  {
    if (header.front() != std::byte{}) {
      return status::fail({ errc::invalid_payload, field::entropy_state, position });
    }
    interval_ = {};
    for (auto item : header.subspan<1>()) {
      interval_.code_ = (interval_.code_ << octet) | std::to_integer<unsigned>(item);
    }
    saved_ = 0;
    if (interval_.code_ == interval_.range_) {
      return status::fail({ errc::invalid_payload, field::entropy_state, position + octet });
    }
    return status::success();
  }

  [[nodiscard]] auto finished() const noexcept -> bool { return interval_.code_ == 0 && saved_ == 0; }

  // Consume a prefix of input and commit updates only for a complete symbol.
  auto next(model &state, bytes &input, command &item) noexcept -> result<bool>
  {
    auto next_state = state.state_;
    trial reader(interval_, bytes(staged_).first(saved_), state.probabilities_, input);
    item = transfer(reader, state, next_state, command{ .length_ = 2, .distance_ = 1 });
    auto const taken = input.size() - reader.offered_.size();
    auto const consumed = input.first(taken);
    input = reader.offered_;
    if (reader.invalid_) { return result<bool>::fail({ errc::invalid_payload, field::entropy_state }); }
    if (reader.missing_) {
      std::ranges::copy(consumed, std::span(staged_).subspan(saved_).begin());
      saved_ += taken;
      return result<bool>::success(false);
    }
    reader.commit();
    interval_ = reader.interval_;
    state.state_ = next_state;
    saved_ = 0;
    return result<bool>::success(true);
  }
};
}// namespace dacoexec::detail::lzma
#endif
