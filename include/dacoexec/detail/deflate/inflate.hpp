//! Incremental decoder for a single RFC 1951 stream.
#ifndef DACOEXEC_DEFLATE_INFLATE_HPP
#define DACOEXEC_DEFLATE_INFLATE_HPP

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <dacoexec/detail/codec/stream_statistics.hpp>
#include <dacoexec/detail/concepts.hpp>
#include <dacoexec/detail/deflate/bits.hpp>
#include <dacoexec/detail/deflate/codes.hpp>
#include <dacoexec/detail/deflate/huffman.hpp>
#include <dacoexec/detail/io/output_sink.hpp>
#include <dacoexec/detail/lz77/history.hpp>
#include <dacoexec/detail/lz77/matcher.hpp>
#include <dacoexec/error.hpp>
#include <optional>
#include <span>
#include <utility>

namespace dacoexec::detail::deflate {
struct inflate_statistics
{
  std::uint64_t input_bytes_ = 0;
  std::uint64_t output_bytes_ = 0;
  std::uint64_t blocks_ = 0;
};

// The literal and distance widths form a single sequence. Repeats may
// cross the boundary, including a repeat of a previous zero width.
template<class R> void read_widths(bit_reader<R> &input, huffman_tree const &header, std::span<unsigned> widths)
{
  constexpr unsigned repeat_previous = 16;
  constexpr unsigned short_zeros = 17;
  constexpr unsigned long_minimum = 11;
  constexpr unsigned long_bits = 7;
  std::size_t next = 0;
  while (next < widths.size()) {
    auto const symbol = header.decode(input);
    unsigned value = 0;
    unsigned count = 1;
    if (symbol < repeat_previous) {
      value = symbol;
    } else if (symbol == repeat_previous) {
      if (next == 0) { throw exception(errc::invalid_payload, "No preceding DEFLATE width"); }
      value = widths.first(next).back();
      count = 3 + input.read(2);
    } else if (symbol == short_zeros) {
      count = 3 + input.read(3);
    } else {
      count = long_minimum + input.read(long_bits);
    }
    if (count > widths.size() - next) { throw exception(errc::invalid_payload, "Excess DEFLATE widths"); }
    std::ranges::fill(widths.subspan(next, count), value);
    next += count;
  }
}

struct decode_trees
{
  huffman_tree literals_;
  huffman_tree distances_;
};

template<class R> [[nodiscard]] auto read_trees(bit_reader<R> &input) -> decode_trees
{
  constexpr unsigned count_bits = 5;
  auto const literal_size = end_of_block + 1 + input.read(count_bits);
  if (literal_size > lengths.symbol_limit()) {
    throw exception(errc::invalid_payload, "Invalid DEFLATE literal count");
  }
  auto const distance_size = 1 + input.read(count_bits);
  auto const header_size = 4 + input.read(4);
  std::array<unsigned, code_length_count> header{};
  for (auto index : std::span(code_length_order).first(header_size)) { header.at(index) = input.read(3); }

  std::array<unsigned, lengths.symbol_limit() + distance_count> widths{};
  auto const combined = std::span(widths).first(literal_size + distance_size);
  read_widths(input, huffman_tree(alphabet::code_length, header), combined);
  return { { alphabet::literal_length, combined.first(literal_size) },
    { alphabet::distance, combined.last(distance_size) } };
}

struct history_limit
{
  unsigned bytes_ = lz77::window_size;
};

// One history spans all block types. Each pull returns a single literal,
// stored byte or complete overlap copy. An empty span marks the block end.
class inflate_block
{
public:
  explicit inflate_block(std::uint64_t limit, history_limit window = {}) : remaining_(limit), window_(window.bytes_) {}

  template<class R> void start(bit_reader<R> &input, unsigned type)
  {
    dynamic_.reset();
    switch (type) {
    case 0:
      input.align();
      stored_ = input.read(max_field_bits);
      if ((stored_ ^ input.read(max_field_bits)) != field_mask(max_field_bits)) {
        throw exception(errc::invalid_payload, "Invalid DEFLATE stored length");
      }
      reserve(stored_);
      break;
    case 1:
      compressed_ = true;
      break;
    case 2:
      dynamic_.emplace(read_trees(input));
      compressed_ = true;
      break;
    default:
      throw exception(errc::invalid_payload, "Invalid DEFLATE block type");
    }
  }

  template<class R> [[nodiscard]] auto next(bit_reader<R> &input) -> std::span<std::byte const>
  {
    if (stored_ != 0) {
      --stored_;
      return literal(input.read(octet));
    }
    if (!compressed_) { return {}; }
    auto const &literals = dynamic_ ? dynamic_->literals_ : fixed_literals;
    auto const symbol = literals.decode(input);
    if (symbol == end_of_block) {
      compressed_ = false;
      return {};
    }
    if (symbol < end_of_block) {
      reserve(1);
      return literal(symbol);
    }
    auto const &distance_tree = dynamic_ ? dynamic_->distances_ : fixed_distances;
    auto const length = lengths.decode(symbol, input);
    auto const distance = distances.decode(distance_tree.decode(input), input);
    if (distance > window_) { throw exception(errc::invalid_payload, "DEFLATE distance exceeds advertised window"); }
    reserve(length);
    std::size_t index = 0;
    history_.copy(distance, length, length, [&](std::byte value) -> void { buffer_.at(index++) = value; });
    return std::span(buffer_).first(length);
  }

  [[nodiscard]] auto remaining() const noexcept -> std::uint64_t { return remaining_; }

private:
  // Reserve the entire operation before emitting even its first byte.
  void reserve(unsigned length)
  {
    if (length > remaining_) { throw exception(errc::output_limit_exceeded, "DEFLATE output exceeds limit"); }
    remaining_ -= length;
  }

  [[nodiscard]] auto literal(unsigned value) -> std::span<std::byte const>
  {
    buffer_.front() = static_cast<std::byte>(value);
    history_.push(buffer_.front());
    return std::span(buffer_).first(1);
  }

  std::uint64_t remaining_;
  unsigned window_;
  lz77::history history_;
  std::array<std::byte, lz77::max_length> buffer_{};
  std::optional<decode_trees> dynamic_;
  unsigned stored_ = 0;
  bool compressed_ = false;
};

template<byte_input_range R> class inflater
{
public:
  inflater(R &source, std::uint64_t limit) : input_(source), block_(limit), limit_(limit) {}

  // Wrappers supply a byte-aligned reader after parsing their header.
  // Keep the same cursor for the trailer, including on single-pass sources.
  inflater(bit_reader<R> input, std::uint64_t limit, history_limit window)
    : input_(std::move(input)), block_(limit, window), limit_(limit), start_(input_.position()), wrapped_(true)
  {}

  [[nodiscard]] auto reader() noexcept -> bit_reader<R> & { return input_; }

  [[nodiscard]] auto next() -> std::span<std::byte const>
  {
    for (;;) {
      auto const token = block_.next(input_);
      if (!token.empty()) { return token; }
      if (final_) {
        input_.align();
        if (!wrapped_ && !input_.empty()) {
          throw exception(errc::invalid_payload, "Trailing bytes after DEFLATE stream");
        }
        return {};
      }
      final_ = input_.read(1) != 0;
      block_.start(input_, input_.read(2));
      codec::checked_add(blocks_, 1);
    }
  }

  [[nodiscard]] auto statistics() const -> inflate_statistics
  { return { (input_.position() - start_) / octet, limit_ - block_.remaining(), blocks_ }; }

private:
  bit_reader<R> input_;
  inflate_block block_;
  std::uint64_t limit_;
  std::uint64_t blocks_ = 0;
  std::uint64_t start_ = 0;
  bool wrapped_ = false;
  bool final_ = false;
};

template<byte_input_range R, io::byte_output_sink S>
[[nodiscard]] auto drain(inflater<R> &stream, S &sink) -> inflate_statistics
{
  constexpr std::size_t buffer_size = 4096;
  std::array<std::byte, buffer_size> buffer{};
  std::size_t pending = 0;
  for (;;) {
    auto const token = stream.next();
    if (token.empty()) { break; }
    for (auto value : token) {
      buffer.at(pending++) = value;
      if (pending == buffer.size()) {
        sink.write(std::span(buffer).first(pending));
        pending = 0;
      }
    }
  }
  if (pending != 0) { sink.write(std::span(buffer).first(pending)); }
  return stream.statistics();
}

template<byte_input_range R, io::byte_output_sink S>
[[nodiscard]] auto inflate(R &source, S &sink, std::uint64_t limit) -> inflate_statistics
{
  inflater stream(source, limit);
  return drain(stream, sink);
}
}// namespace dacoexec::detail::deflate
#endif// DACOEXEC_DEFLATE_INFLATE_HPP
