//! Block writers and bounded input staging for raw RFC 1951 streams.
#ifndef DACOEXEC_DEFLATE_ENCODE_HPP
#define DACOEXEC_DEFLATE_ENCODE_HPP

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <dacoexec/detail/codec/encode_io.hpp>
#include <dacoexec/detail/codec/stream_statistics.hpp>
#include <dacoexec/detail/concepts.hpp>
#include <dacoexec/detail/deflate/bits.hpp>
#include <dacoexec/detail/deflate/codes.hpp>
#include <dacoexec/detail/deflate/dynamic.hpp>
#include <dacoexec/detail/deflate/huffman.hpp>
#include <dacoexec/detail/io/output_sink.hpp>
#include <dacoexec/detail/lz77/matcher.hpp>
#include <dacoexec/detail/support/byte.hpp>
#include <dacoexec/encoder.hpp>
#include <dacoexec/error.hpp>
#include <dacoexec/result.hpp>
#include <functional>
#include <limits>
#include <ranges>
#include <span>
#include <stop_token>
#include <utility>
#include <vector>

namespace dacoexec::detail::deflate {
inline constexpr std::size_t max_block_size = std::numeric_limits<std::uint16_t>::max();

struct encode_statistics
{
  std::uint64_t input_bytes_ = 0;
  std::uint64_t output_bytes_ = 0;
  std::uint64_t blocks_ = 0;
};

template<class S> auto write_stored(bit_writer<S> &output, std::span<std::byte const> block, bool final) -> result<void>
{
  if (block.size() > max_block_size) { return result<void>::fail({ errc::invalid_argument, field::stored_length }); }
  auto status = output.write(final, 1);
  if (status.has_value()) { status = output.write(0, 2); }
  if (status.has_value()) { status = output.align(); }
  auto const length = static_cast<unsigned>(block.size());
  if (status.has_value()) { status = output.write(length, max_field_bits); }
  if (status.has_value()) { status = output.write(length ^ max_block_size, max_field_bits); }
  return status.has_value() ? output.write_aligned(block) : status;
}

template<class Output> auto write_symbol(Output &output, huffman_tree const &tree, unsigned symbol) -> result<void>
{
  auto const word = tree.code(symbol);
  if (auto const *error = word.error_if()) { return result<void>::fail(*error); }
  return output.write_code(word.value_if()->bits_, word.value_if()->width_);
}

template<class Output> auto write_field(Output &output, huffman_tree const &tree, match_code code) -> result<void>
{
  auto const symbol = write_symbol(output, tree, code.symbol_);
  return symbol.has_value() ? output.write(code.extra_, code.width_) : symbol;
}

template<class Output>
auto write_tokens(Output &output,
  huffman_tree const &literals,
  std::span<lz77::token const> tokens,
  huffman_tree const &distance_tree) -> result<void>
{
  for (auto const &token : tokens) {
    if (token.distance_ == 0) {
      auto const written = write_symbol(output, literals, std::to_integer<unsigned>(token.literal_));
      if (!written.has_value()) { return written; }
    } else {
      auto const length_code = lengths.encode(token.length_);
      if (auto const *error = length_code.error_if()) { return result<void>::fail(*error); }
      auto const distance_code = distances.encode(token.distance_);
      if (auto const *error = distance_code.error_if()) { return result<void>::fail(*error); }
      auto const length = write_field(output, literals, *length_code.value_if());
      if (!length.has_value()) { return length; }
      auto const distance = write_field(output, distance_tree, *distance_code.value_if());
      if (!distance.has_value()) { return distance; }
    }
  }
  return write_symbol(output, literals, end_of_block);
}

template<class Output> auto write_fixed(Output &output, std::span<lz77::token const> tokens, bool final) -> result<void>
{
  auto const header = output.write(static_cast<unsigned>(final) | 2U, 3);
  return header.has_value() ? write_tokens(output, fixed_literals, tokens, fixed_distances) : header;
}

template<class Output>
auto write_dynamic(Output &output, std::span<lz77::token const> tokens, dynamic_codes const &codes, bool final)
  -> result<void>
{
  constexpr unsigned count_bits = 5;
  auto const &header = codes.header_;
  auto status = output.write(static_cast<unsigned>(final) | 4U, 3);
  if (status.has_value()) { status = output.write(header.literal_size_ - min_literals, count_bits); }
  if (status.has_value()) { status = output.write(header.distance_size_ - 1, count_bits); }
  if (status.has_value()) { status = output.write(header.header_size_ - min_header, 4); }
  if (!status.has_value()) { return status; }
  for (auto symbol : std::span(code_length_order).first(header.header_size_)) {
    auto const sent = output.write(header.widths_.at(symbol), 3);
    if (!sent.has_value()) { return sent; }
  }
  for (auto const &run : header.runs_) {
    auto const sent = write_field(output, codes.code_lengths_, run);
    if (!sent.has_value()) { return sent; }
  }
  return write_tokens(output, codes.literals_, tokens, codes.distances_);
}

inline auto fixed_cost(std::uint64_t offset, std::span<lz77::token const> tokens, bool final) -> result<std::uint64_t>
{
  bit_count count;
  auto const counted = write_fixed(count, tokens, final);
  if (auto const *error = counted.error_if()) { return result<std::uint64_t>::fail(*error); }
  return count.cost(offset, final);
}

inline auto
  dynamic_cost(std::uint64_t offset, std::span<lz77::token const> tokens, dynamic_codes const &codes, bool final)
    -> result<std::uint64_t>
{
  bit_count count;
  auto const counted = write_dynamic(count, tokens, codes, final);
  if (auto const *error = counted.error_if()) { return result<std::uint64_t>::fail(*error); }
  return count.cost(offset, final);
}

enum class block_type : std::uint8_t { stored, fixed, dynamic };

struct block_costs
{
  std::uint64_t fixed_;
  std::uint64_t stored_;
  std::uint64_t dynamic_;

  [[nodiscard]] constexpr auto cheapest() const noexcept -> block_type
  {
    if (dynamic_ < std::min(fixed_, stored_)) { return block_type::dynamic; }
    return fixed_ <= stored_ ? block_type::fixed : block_type::stored;
  }
};

class block_encoder
{
public:
  template<class S> auto operator()(bit_writer<S> &output, std::span<std::byte const> block, bool final) -> result<void>
  {
    // Bound the matcher's history plus input before its allocation or
    // position arithmetic, including on 32-bit native implementations.
    static_assert(max_block_size <= std::numeric_limits<std::size_t>::max() - lz77::window_size);
    if (block.size() > max_block_size) { return result<void>::fail({ errc::invalid_argument, field::plain_size }); }
    tokens_.clear();
    tokens_.reserve(block.size());
    if (block.size() < lz77::min_length) {
      // At most two literals cost at most 28 fixed bits before final
      // padding. Even a minimal dynamic header needs 29 bits. Rounding
      // both up to a byte cannot reverse the order, and fixed wins ties.
      for (auto value : block) { tokens_.push_back({ .literal_ = value }); }
      return write_fixed(output, tokens_, final);
    }
    lz77::matcher(block, history_).parse([this](lz77::token token) -> void { tokens_.push_back(token); });
    if (!final) { retain(block); }

    auto const offset = static_cast<std::size_t>(output.position() % octet);
    dynamic_codes codes;
    auto const built = codes.build(tokens_);
    if (!built.has_value()) { return built; }
    auto const fixed = fixed_cost(offset, tokens_, final);
    if (auto const *error = fixed.error_if()) { return result<void>::fail(*error); }
    auto const stored = stored_cost({ .offset_ = offset, .bytes_ = block.size() });
    if (auto const *error = stored.error_if()) { return result<void>::fail(*error); }
    auto const dynamic = dynamic_cost(offset, tokens_, codes, final);
    if (auto const *error = dynamic.error_if()) { return result<void>::fail(*error); }
    block_costs const costs{
      .fixed_ = *fixed.value_if(), .stored_ = *stored.value_if(), .dynamic_ = *dynamic.value_if()
    };
    auto const choice = costs.cheapest();
    if (choice == block_type::fixed) { return write_fixed(output, tokens_, final); }
    if (choice == block_type::stored) { return write_stored(output, block, final); }
    return write_dynamic(output, tokens_, codes, final);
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

struct raw_framing
{
  static auto start(auto & /*output*/) -> result<void> { return result<void>::success(); }

  static void update(std::span<std::byte const> /*input*/) noexcept {}

  static auto finish(auto & /*output*/, ::dacoexec::encode_statistics & /*stats*/) -> result<void>
  { return result<void>::success(); }
};

template<class Output, class Framing> class stream_writer
{
  Output output_;
  bit_writer<Output> bits_{ output_ };
  block_encoder blocks_;
  Framing framing_;

public:
  stream_writer(Output output, Framing framing) : output_(output), framing_(framing) {}

  stream_writer(stream_writer const &) = delete;
  auto operator=(stream_writer const &) -> stream_writer & = delete;
  stream_writer(stream_writer &&) = delete;
  auto operator=(stream_writer &&) -> stream_writer & = delete;
  ~stream_writer() = default;

  auto start() -> result<void> { return framing_.start(output_); }

  auto write(std::span<std::byte const> input, bool final) -> result<void>
  {
    framing_.update(input);
    return blocks_(bits_, input, final);
  }

  auto finish(::dacoexec::encode_statistics &stats) -> result<void>
  {
    auto const aligned = bits_.align();
    if (!aligned.has_value()) { return aligned; }
    return framing_.finish(output_, stats);
  }
};

auto encode_framed(encode_source auto &source,
  encode_sink auto &sink,
  auto options,
  std::stop_token const &stop,
  auto framing) -> codec::encode_result
{
  return codec::encode_stream(
    source, sink, options, stop, { .maximum_ = max_block_size, .deflate_ = true }, [framing](auto output) -> auto {
      return stream_writer(output, framing);
    });
}

auto encode(encode_source auto &source, encode_sink auto &sink, auto options, std::stop_token const &stop)
  -> codec::encode_result
{ return encode_framed(source, sink, options, stop, raw_framing{}); }

inline void validate_block_size(std::size_t block_size)
{
  if (block_size == 0 || block_size > max_block_size) {
    throw exception(errc::invalid_argument, "DEFLATE block size must be in [1, 65535]");
  }
}

// Keep the writer's pending bits and the matcher's history across requests.
// Checking the source sentinel after a full block resolves BFINAL without
// staging a second block. Empty input still gets one final block.
template<byte_input_range R, io::byte_output_sink S, class Emit> class encoder
{
public:
  encoder(R &source, S &sink, std::size_t block_size, Emit emit)
    : cursor_(std::ranges::begin(source)), end_(std::ranges::end(source)), output_(sink), block_size_(block_size),
      emit_(std::move(emit))
  { block_.reserve(block_size); }

  [[nodiscard]] auto next() -> bool
  {
    if (finished_) { return false; }
    block_.clear();
    while (block_.size() < block_size_ && cursor_ != end_) {
      codec::checked_add(stats_.input_bytes_, 1);
      block_.push_back(support::to_byte(static_cast<std::ranges::range_value_t<R>>(*cursor_)));
      std::ranges::advance(cursor_, 1);
    }
    finished_ = block_.size() < block_size_ || cursor_ == end_;
    auto written = emit_(output_, std::span<std::byte const>(block_), finished_);
    if (finished_ && written.has_value()) { written = output_.align(); }
    if (auto const *error = written.error_if()) { throw exception(error->code_, "DEFLATE output failed"); }
    codec::checked_add(stats_.blocks_, 1);
    return true;
  }

  [[nodiscard]] auto statistics() const -> encode_statistics
  { return { stats_.input_bytes_, output_.position() / octet, stats_.blocks_ }; }

private:
  std::ranges::iterator_t<R> cursor_;
  std::ranges::sentinel_t<R> end_;
  bit_writer<S> output_;
  std::size_t block_size_;
  Emit emit_;
  std::vector<std::byte> block_;
  encode_statistics stats_;
  bool finished_ = false;
};

template<byte_input_range R, io::byte_output_sink S, class Emit>
[[nodiscard]] auto encode(R &source, S &sink, std::size_t block_size, Emit emit) -> encode_statistics
{
  validate_block_size(block_size);
  encoder stream(source, sink, block_size, std::move(emit));
  while (stream.next()) {}
  return stream.statistics();
}
}// namespace dacoexec::detail::deflate
#endif// DACOEXEC_DEFLATE_ENCODE_HPP
