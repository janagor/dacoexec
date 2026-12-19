//! Block writers and bounded input staging for raw RFC 1951 streams.
#ifndef DACOEXEC_DEFLATE_ENCODE_HPP
#define DACOEXEC_DEFLATE_ENCODE_HPP

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <dacoexec/detail/codec/stream_statistics.hpp>
#include <dacoexec/detail/concepts.hpp>
#include <dacoexec/detail/deflate/bits.hpp>
#include <dacoexec/detail/deflate/codes.hpp>
#include <dacoexec/detail/deflate/dynamic.hpp>
#include <dacoexec/detail/deflate/huffman.hpp>
#include <dacoexec/detail/io/output_sink.hpp>
#include <dacoexec/detail/lz77/matcher.hpp>
#include <dacoexec/detail/support/byte.hpp>
#include <dacoexec/error.hpp>
#include <limits>
#include <ranges>
#include <span>
#include <vector>

namespace dacoexec::detail::deflate {
inline constexpr std::size_t max_block_size = std::numeric_limits<std::uint16_t>::max();

struct encode_statistics
{
  std::uint64_t input_bytes_ = 0;
  std::uint64_t output_bytes_ = 0;
  std::uint64_t blocks_ = 0;
};

template<class S> void write_stored(bit_writer<S> &output, std::span<std::byte const> block, bool final)
{
  if (block.size() > max_block_size) { throw exception(errc::invalid_argument, "Oversized DEFLATE stored block"); }
  output.write(final, 1);
  output.write(0, 2);
  output.align();
  auto const length = static_cast<unsigned>(block.size());
  output.write(length, max_field_bits);
  output.write(length ^ field_mask(max_field_bits), max_field_bits);
  output.write_aligned(block);
}

// Counting and writing traverse exactly the same codes. No candidate stream
// needs to be buffered. Extra bits always use low-bit-first field order.
struct bit_count
{
  std::size_t bits_ = 0;

  void write(unsigned /*value*/, unsigned width) { bits_ += width; }

  void write_code(unsigned /*value*/, unsigned width) { bits_ += width; }
};

template<class Output> void write_symbol(Output &output, huffman_tree const &tree, unsigned symbol)
{
  auto const word = tree.code(symbol);
  output.write_code(word.bits_, word.width_);
}

template<class Output> void write_field(Output &output, huffman_tree const &tree, match_code field)
{
  write_symbol(output, tree, field.symbol_);
  output.write(field.extra_, field.width_);
}

template<class Output>
void write_tokens(Output &output,
  huffman_tree const &literals,
  std::span<lz77::token const> tokens,
  huffman_tree const &distance_tree)
{
  for (auto const &token : tokens) {
    if (token.distance_ == 0) {
      write_symbol(output, literals, std::to_integer<unsigned>(token.literal_));
    } else {
      write_field(output, literals, lengths.encode(static_cast<unsigned>(token.length_)));
      write_field(output, distance_tree, distances.encode(static_cast<unsigned>(token.distance_)));
    }
  }
  write_symbol(output, literals, end_of_block);
}

template<class Output> void write_fixed(Output &output, std::span<lz77::token const> tokens, bool final)
{
  output.write(final, 1);
  output.write(1, 2);
  write_tokens(output, fixed_literals, tokens, fixed_distances);
}

template<class Output>
void write_dynamic(Output &output, std::span<lz77::token const> tokens, dynamic_codes const &codes, bool final)
{
  constexpr unsigned count_bits = 5;
  auto const &header = codes.header_;
  output.write(final, 1);
  output.write(2, 2);
  output.write(header.literal_size_ - min_literals, count_bits);
  output.write(header.distance_size_ - 1, count_bits);
  output.write(header.header_size_ - min_header, 4);
  for (auto symbol : std::span(code_length_order).first(header.header_size_)) {
    output.write(header.widths_.at(symbol), 3);
  }
  for (auto const &run : header.runs_) { write_field(output, codes.code_lengths_, run); }
  write_tokens(output, codes.literals_, tokens, codes.distances_);
}

[[nodiscard]] constexpr auto padding(std::size_t position) noexcept -> std::size_t
{ return (octet - (position % octet)) % octet; }

[[nodiscard]] constexpr auto stored_cost(std::size_t offset, std::size_t size) noexcept -> std::size_t
{
  constexpr std::size_t header = 3;
  return header + padding(offset + header) + (std::size_t{ 2 } * max_field_bits) + (size * octet);
}

[[nodiscard]] inline auto fixed_cost(std::size_t offset, std::span<lz77::token const> tokens, bool final) -> std::size_t
{
  bit_count count;
  write_fixed(count, tokens, final);
  return count.bits_ + (final ? padding(offset + count.bits_) : 0);
}

[[nodiscard]] inline auto
  dynamic_cost(std::size_t offset, std::span<lz77::token const> tokens, dynamic_codes const &codes, bool final)
    -> std::size_t
{
  bit_count count;
  write_dynamic(count, tokens, codes, final);
  return count.bits_ + (final ? padding(offset + count.bits_) : 0);
}

enum class block_type : std::uint8_t { stored, fixed, dynamic };

struct block_costs
{
  std::size_t fixed_;
  std::size_t stored_;
  std::size_t dynamic_;

  [[nodiscard]] constexpr auto cheapest() const noexcept -> block_type
  {
    if (dynamic_ < std::min(fixed_, stored_)) { return block_type::dynamic; }
    return fixed_ <= stored_ ? block_type::fixed : block_type::stored;
  }
};

class block_encoder
{
public:
  template<class S> void operator()(bit_writer<S> &output, std::span<std::byte const> block, bool final)
  {
    tokens_.clear();
    tokens_.reserve(block.size());
    if (block.size() < lz77::min_length) {
      // At most two literals cost at most 28 fixed bits before final
      // padding. Even a minimal dynamic header needs 29 bits. Rounding
      // both up to a byte cannot reverse the order, and fixed wins ties.
      for (auto value : block) { tokens_.push_back({ .literal_ = value }); }
      write_fixed(output, tokens_, final);
      return;
    }
    lz77::matcher(block, history_).parse([this](lz77::token token) -> void { tokens_.push_back(token); });
    if (!final) { retain(block); }

    auto const offset = static_cast<std::size_t>(output.position() % octet);
    dynamic_codes const codes(token_widths(tokens_));
    block_costs const costs{ .fixed_ = fixed_cost(offset, tokens_, final),
      .stored_ = stored_cost(offset, block.size()),
      .dynamic_ = dynamic_cost(offset, tokens_, codes, final) };
    switch (costs.cheapest()) {
    case block_type::fixed:
      write_fixed(output, tokens_, final);
      break;
    case block_type::stored:
      write_stored(output, block, final);
      break;
    case block_type::dynamic:
      write_dynamic(output, tokens_, codes, final);
      break;
    }
  }

private:
  // Keep the most recent 32 KiB of plaintext even if this block is stored.
  void retain(std::span<std::byte const> block)
  {
    auto const tail = block.last(std::min(block.size(), lz77::window_size));
    auto const keep = std::min(history_.size(), lz77::window_size - tail.size());
    history_.reserve(lz77::window_size);
    history_.erase(history_.begin(), history_.end() - static_cast<std::ptrdiff_t>(keep));
    history_.insert(history_.end(), tail.begin(), tail.end());
  }

  std::vector<std::byte> history_;
  std::vector<lz77::token> tokens_;
};

template<byte_input_range R, io::byte_output_sink S, class Emit>
[[nodiscard]] auto encode(R &source, S &sink, std::size_t block_size, Emit emit) -> encode_statistics
{
  if (block_size == 0 || block_size > max_block_size) {
    throw exception(errc::invalid_argument, "DEFLATE block size must be in [1, 65535]");
  }
  bit_writer output(sink);
  encode_statistics stats;
  std::vector<std::byte> block;
  block.reserve(block_size);
  // A full block stays pending until the next byte proves BFINAL must be zero.
  // Empty input and exact multiples both end with one final emission.
  for (auto &&value : source) {
    if (block.size() == block_size) {
      emit(output, std::span<std::byte const>(block), false);
      codec::checked_add(stats.blocks_, 1);
      block.clear();
    }
    codec::checked_add(stats.input_bytes_, 1);
    block.push_back(support::to_byte(static_cast<std::ranges::range_value_t<R>>(value)));
  }
  emit(output, std::span<std::byte const>(block), true);
  codec::checked_add(stats.blocks_, 1);
  output.align();
  stats.output_bytes_ = output.position() / octet;
  return stats;
}
}// namespace dacoexec::detail::deflate
#endif// DACOEXEC_DEFLATE_ENCODE_HPP
