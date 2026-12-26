//! Translate RUNA, RUNB and move-to-front ranks into one bounded BWT column.
#ifndef DACOEXEC_DETAIL_BZIP2_INPUT_SYMBOLS_HPP
#define DACOEXEC_DETAIL_BZIP2_INPUT_SYMBOLS_HPP
#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <dacoexec/detail/bzip2/common.hpp>
#include <dacoexec/detail/codec/step.hpp>
#include <dacoexec/detail/mtf/list.hpp>
#include <dacoexec/result.hpp>
#include <span>

namespace dacoexec::detail::bzip2 {
class input_symbols
{
  mtf::list ranks_;
  std::size_t unit_ = 1;
  std::size_t pending_ = 0;
  std::size_t count_ = 0;
  std::byte value_{};

public:
  [[nodiscard]] auto count() const noexcept -> std::size_t { return count_; }

  [[nodiscard]] auto pending() const noexcept -> bool { return pending_ != 0; }

  // The EOB symbol is consumed by the block parser.
  auto accept(unsigned symbol, alphabet const &map, std::span<std::byte> column, std::uint64_t start) noexcept
    -> result<void>
  {
    auto const invalid = result<void>::fail({ errc::invalid_payload, field::body, start });
    if (symbol <= run_b) {
      auto const digits = symbol == run_a ? 1U : 2U;
      if (unit_ > (column.size() - count_) / digits) { return invalid; }
      value_ = map.bytes_.at(std::to_integer<unsigned>(ranks_.symbols().front()));
      pending_ = unit_ * digits;
      unit_ *= 2;// The member limit is at most 900000 bytes.
      expand(column);
    } else {
      if (symbol >= map.eob() || count_ == column.size()) { return invalid; }
      auto const rank = ranks_.decode(static_cast<std::byte>(symbol - 1));
      column.subspan(count_++).front() = map.bytes_.at(std::to_integer<unsigned>(rank));
      unit_ = 1;
    }
    return result<void>::success();
  }

  void expand(std::span<std::byte> column) noexcept
  {
    auto const size = std::min(pending_, codec::step_slice);
    std::ranges::fill(column.subspan(count_, size), value_);
    pending_ -= size;
    count_ += size;
  }
};
}// namespace dacoexec::detail::bzip2
#endif
