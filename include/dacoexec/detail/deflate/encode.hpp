//! Block writers and bounded input staging for raw RFC 1951 streams.
#ifndef DACOEXEC_DEFLATE_ENCODE_HPP
#define DACOEXEC_DEFLATE_ENCODE_HPP

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <dacoexec/detail/codec/count.hpp>
#include <dacoexec/detail/codec/encode_io.hpp>
#include <dacoexec/detail/deflate/bits.hpp>
#include <dacoexec/detail/deflate/codes.hpp>
#include <dacoexec/detail/deflate/dynamic.hpp>
#include <dacoexec/detail/deflate/huffman.hpp>
#include <dacoexec/detail/deflate/input_bits.hpp>
#include <dacoexec/detail/deflate/matches.hpp>
#include <dacoexec/detail/lz77/matcher.hpp>
#include <dacoexec/encoder.hpp>
#include <dacoexec/errc.hpp>
#include <dacoexec/result.hpp>
#include <dacoexec/trace.hpp>
#include <functional>
#include <limits>
#include <optional>
#include <span>
#include <stop_token>
#include <utility>
#include <vector>

namespace dacoexec::detail::deflate {
inline constexpr std::size_t max_block_size = std::numeric_limits<std::uint16_t>::max();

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

using block_type = trace::block_mode;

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

  [[nodiscard]] constexpr auto reason() const noexcept -> trace::reason
  {
    auto const best = std::min({ fixed_, stored_, dynamic_ });
    auto const tied =
      (best == fixed_ && (best == stored_ || best == dynamic_)) || (best == stored_ && best == dynamic_);
    return tied ? trace::reason::tie_break : trace::reason::lowest_cost;
  }
};

struct no_choices
{
};

template<trace::choice_observer Observer> class choices
{
  std::reference_wrapper<Observer> callback_;
  std::uint64_t header_bytes_;
  std::uint64_t source_ = 0;
  std::uint64_t blocks_ = 0;
  trace::control action_ = trace::control::proceed;

public:
  choices(Observer &observer, std::uint64_t header_bytes) noexcept : callback_(observer), header_bytes_(header_bytes) {}

  [[nodiscard]] auto cancelled() const noexcept -> bool { return action_ == trace::control::cancel; }

  auto decide(std::uint64_t position,
    std::span<std::byte const> block,
    bool final,
    std::optional<block_costs> costs = std::nullopt) noexcept -> result<void>
  {
    if (action_ != trace::control::proceed) { return result<void>::success(); }
    auto const begin = source_;
    auto status = codec::advance_count(source_, block.size(), field::input);
    if (status.has_value()) { status = codec::advance_bytes_as_bits(position, header_bytes_); }
    if (status.has_value()) { status = codec::advance_count(blocks_, 1, field::block_count); }
    if (!status.has_value()) { return status; }
    trace::choice decision{};
    decision.block_ = blocks_;
    decision.source_ = { .begin_ = begin, .end_ = source_ };
    decision.bit_offset_ = position;
    decision.final_ = final;
    if (costs.has_value()) {
      decision.mode_ = costs->cheapest();
      decision.reason_ = costs->reason();
      decision.fixed_ = costs->fixed_;
      decision.stored_ = costs->stored_;
      decision.dynamic_ = costs->dynamic_;
    }
    action_ = callback_.get()(std::as_const(decision));
    return result<void>::success();
  }
};

class block_encoder
{
public:
  template<class S> auto operator()(bit_writer<S> &output, std::span<std::byte const> block, bool final) -> result<void>
  {
    no_choices silent;
    return (*this)(output, block, final, silent);
  }

  template<class S>
  auto operator()(bit_writer<S> &output, std::span<std::byte const> block, bool final, auto &observer) -> result<void>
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
      if constexpr (requires { observer.cancelled(); }) {
        auto const announced = observer.decide(output.position(), block, final);
        if (!announced.has_value() || observer.cancelled()) { return announced; }
      }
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
    if constexpr (requires { observer.cancelled(); }) {
      auto const announced = observer.decide(output.position(), block, final, costs);
      if (!announced.has_value() || observer.cancelled()) { return announced; }
    }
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

  static auto finish(auto & /*output*/, encode_statistics & /*stats*/) -> result<void>
  { return result<void>::success(); }
};

template<class Output, class Framing, class Observations> class stream_writer
{
  Output output_;
  bit_writer<Output> bits_{ output_ };
  block_encoder blocks_;
  Framing framing_;
  [[no_unique_address]] Observations observer_;

public:
  stream_writer(Output output, Framing framing, Observations observer)
    : output_(output), framing_(framing), observer_(observer)
  {}

  stream_writer(stream_writer const &) = delete;
  auto operator=(stream_writer const &) -> stream_writer & = delete;
  stream_writer(stream_writer &&) = delete;
  auto operator=(stream_writer &&) -> stream_writer & = delete;
  ~stream_writer() = default;

  auto start() -> result<void> { return framing_.start(output_); }

  auto write(std::span<std::byte const> input, bool final) -> result<void>
  {
    framing_.update(input);
    return blocks_(bits_, input, final, observer_);
  }

  // Cppcheck treats the requires-expression as a function body.
  [[nodiscard]] auto cancelled() const noexcept -> bool
    // cppcheck-suppress missingReturn
    requires requires { observer_.cancelled(); }
  { return observer_.cancelled(); }

  auto finish(encode_statistics &stats) -> result<void>
  {
    auto const aligned = bits_.align();
    if (!aligned.has_value()) { return aligned; }
    return framing_.finish(output_, stats);
  }
};

template<class Observations = no_choices>
auto encode_framed(encode_source auto &source,
  encode_sink auto &sink,
  auto options,
  std::stop_token const &stop,
  auto framing,
  Observations observer = {}) -> codec::encode_result
{
  return codec::encode_stream(source,
    sink,
    options,
    stop,
    { .maximum_ = max_block_size, .last_block_ = true },
    [framing, observer](auto output) -> auto { return stream_writer(output, framing, observer); });
}

auto encode(encode_source auto &source, encode_sink auto &sink, auto options, std::stop_token const &stop)
  -> codec::encode_result
{ return encode_framed(source, sink, options, stop, raw_framing{}); }

}// namespace dacoexec::detail::deflate
#endif// DACOEXEC_DEFLATE_ENCODE_HPP
