//! Incremental dynamic counts, code-length alphabet and combined widths.
#ifndef DACOEXEC_DEFLATE_DYNAMIC_HEADER_HPP
#define DACOEXEC_DEFLATE_DYNAMIC_HEADER_HPP
#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <dacoexec/detail/codec/step.hpp>
#include <dacoexec/detail/codec/trace.hpp>
#include <dacoexec/detail/deflate/decode_table.hpp>
#include <dacoexec/detail/deflate/matches.hpp>
#include <dacoexec/trace.hpp>
#include <span>

namespace dacoexec::detail::deflate {
class dynamic_reader
{
  using outcome = codec::step_result;
  enum class stage : std::uint8_t { literals, hdist, header, ordered, width, repeat, build };
  stage next_ = stage::literals;
  unsigned literal_size_ = 0;
  unsigned distance_size_ = 0;
  unsigned header_size_ = 0;
  unsigned index_ = 0;
  unsigned repeat_ = 0;
  std::uint64_t start_ = 0;
  std::uint64_t repeat_start_ = 0;
  std::array<unsigned, code_length_count> header_{};
  std::array<unsigned, length_ranges.symbol_limit() + distance_count> widths_{};
  decode_table codes_{};
  static constexpr unsigned previous = 16;
  static constexpr unsigned short_zeros = 17;

  static constexpr auto more() noexcept -> outcome { return outcome::success(step_status::yielded); }

  static constexpr auto invalid(field operation, std::uint64_t position) noexcept -> outcome
  { return outcome::fail({ errc::invalid_payload, operation, position }); }

  auto append(unsigned value, unsigned count) noexcept -> outcome
  {
    auto const total = literal_size_ + distance_size_;
    if (count > total - index_) { return invalid(field::width_repeat, repeat_start_); }
    std::ranges::fill(std::span(widths_).subspan(index_, count), value);
    index_ += count;
    next_ = index_ == total ? stage::build : stage::width;
    return more();
  }

  auto read_repeat(auto &reader, auto &pages) noexcept -> outcome
  {
    constexpr unsigned long_bits = 7;
    auto const zeros_width = repeat_ == short_zeros ? 3U : long_bits;
    auto const width = repeat_ == previous ? 2U : zeros_width;
    return reader.read(pages, width, field::width_repeat, [&](unsigned value, std::uint64_t start) noexcept -> outcome {
      if constexpr (codec::observed<decltype(pages)>) {
        pages.block_field(trace::part::repeat_extra, start, value, index_);
      }
      constexpr unsigned long_base = 11;
      auto const base = repeat_ > short_zeros ? long_base : 3U;
      auto const repeated = repeat_ == previous ? std::span(widths_).first(index_).back() : 0U;
      return append(repeated, base + value);
    });
  }

  auto build(auto const &pages) noexcept -> outcome
  {
    auto const widths = std::span(widths_);
    if (!literals_.build(alphabet::literal_length, widths.first(literal_size_)).has_value()) {
      return invalid(field::literal_tree, start_);
    }
    // A repeated width can straddle the two alphabets. The position
    // identifies the start of the combined encoded sequence.
    if (!distances_.build(alphabet::distance, widths.subspan(literal_size_, distance_size_)).has_value()) {
      return invalid(field::distance_tree, start_);
    }
    if constexpr (codec::observed<decltype(pages)>) {
      pages.install(trace::alphabet::literal_length, widths.first(literal_size_));
      pages.install(trace::alphabet::distance, widths.subspan(literal_size_, distance_size_));
    }
    return outcome::success(step_status::done);
  }

public:
  decode_table literals_{};
  decode_table distances_{};

  void reset() noexcept { next_ = stage::literals; }

  auto advance(auto &reader, auto &pages) noexcept -> outcome
  {
    constexpr unsigned count_bits = 5;
    switch (next_) {
    case stage::literals:
      return reader.read(
        pages, count_bits, field::literal_tree, [&](unsigned value, std::uint64_t start) noexcept -> outcome {
          if constexpr (codec::observed<decltype(pages)>) { pages.block_field(trace::part::hlit, start, value); }
          literal_size_ = end_of_block + 1 + value;
          if (literal_size_ > length_ranges.symbol_limit()) { return invalid(field::literal_tree, start); }
          next_ = stage::hdist;
          return more();
        });
    case stage::hdist:
      return reader.read(
        pages, count_bits, field::distance_tree, [&](unsigned value, std::uint64_t start) noexcept -> outcome {
          if constexpr (codec::observed<decltype(pages)>) { pages.block_field(trace::part::hdist, start, value); }
          distance_size_ = 1 + value;
          next_ = stage::header;
          return more();
        });
    case stage::header:
      return reader.read(pages, 4, field::width_tree, [&](unsigned value, std::uint64_t start) noexcept -> outcome {
        if constexpr (codec::observed<decltype(pages)>) { pages.block_field(trace::part::hclen, start, value); }
        header_size_ = 4 + value;
        index_ = 0;
        header_.fill(0);
        start_ = pages.state_.progress_.bit_offset_;
        next_ = stage::ordered;
        return more();
      });
    case stage::ordered:
      return reader.read(pages, 3, field::width_tree, [&](unsigned value, std::uint64_t start) noexcept -> outcome {
        auto const index = std::span(code_length_order).subspan(index_).front();
        if constexpr (codec::observed<decltype(pages)>) {
          pages.block_field(trace::part::ordered_width, start, value, index);
        }
        std::span(header_).subspan(index).front() = value;
        if (++index_ == header_size_) {
          if (!codes_.build(alphabet::code_length, header_).has_value()) { return invalid(field::width_tree, start_); }
          if constexpr (codec::observed<decltype(pages)>) { pages.install(trace::alphabet::code_length, header_); }
          index_ = 0;
          start_ = pages.state_.progress_.bit_offset_;
          next_ = stage::width;
        }
        return more();
      });
    case stage::width:
      return reader.symbol(
        pages, codes_, field::width_tree, [&](unsigned value, std::uint64_t start) noexcept -> outcome {
          if constexpr (codec::observed<decltype(pages)>) {
            pages.block_field(trace::part::width_symbol, start, value, index_);
          }
          if (value < previous) { return append(value, 1); }
          if (value == previous && index_ == 0) { return invalid(field::width_repeat, start); }
          repeat_ = value;
          repeat_start_ = start;
          next_ = stage::repeat;
          return more();
        });
    case stage::repeat:
      return read_repeat(reader, pages);
    case stage::build:
      return build(pages);
    }
    return outcome::fail({ errc::invalid_state, field::session });
  }
};
}// namespace dacoexec::detail::deflate
#endif
