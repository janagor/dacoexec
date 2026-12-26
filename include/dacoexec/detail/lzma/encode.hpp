//! LZMA carry propagation and bounded greedy matching.
#ifndef DACOEXEC_DETAIL_LZMA_ENCODE_HPP
#define DACOEXEC_DETAIL_LZMA_ENCODE_HPP
#include <dacoexec/detail/codec/encode_io.hpp>
#include <dacoexec/detail/lz77/matcher.hpp>
#include <dacoexec/detail/lzma/trees.hpp>

namespace dacoexec::detail::lzma {
using dacoexec::lzma::raw_stream;
inline constexpr std::size_t search_window = 65536;

template<class Output> class range_encoder
{
  static constexpr std::uint32_t carry_threshold = 0xff000000U;
  static constexpr unsigned high_byte = 24;
  static constexpr unsigned width = 32;
  Output output_;
  static constexpr std::size_t page_size = 4096;
  std::array<std::byte, page_size> page_{};
  std::size_t filled_{};
  std::optional<failure> error_;
  std::uint64_t low_{};
  std::uint32_t range_ = end_distance;
  unsigned cache_{};
  std::uint64_t pending_ = 1;

  void put(std::byte value)
  {
    page_.at(filled_++) = value;
    if (filled_ == page_.size()) { flush(); }
  }

  // Trailing FF bytes cannot be sent until carry into the cached byte
  // is known. A count suffices even for a run spanning many input pages.
  void shift()
  {
    auto const low = static_cast<std::uint32_t>(low_);
    auto const carry = static_cast<unsigned>(low_ >> width);
    if (low < carry_threshold || carry != 0) {
      auto next = cache_;
      while (pending_ != 0 && !error_) {
        put(static_cast<std::byte>(next + carry));
        --pending_;
        next = std::numeric_limits<std::uint8_t>::max();
      }
      cache_ = low >> high_byte;
    }
    if (pending_ == unknown) {
      error_ = failure{ errc::numeric_overflow, field::output };
      return;
    }
    ++pending_;
    low_ = low << octet;
  }

  void normalize()
  {
    if (range_ < top) {
      range_ <<= octet;
      shift();
    }
  }

public:
  probabilities table_{};

  explicit range_encoder(Output output) : output_(output) {}

  void flush()
  {
    if (error_ || filled_ == 0) { return; }
    auto const written = output_.write(bytes(page_).first(filled_));
    if (auto const *error = written.error_if()) { error_ = *error; }
    filled_ = 0;
  }

  [[nodiscard]] auto result() const -> status { return error_ ? status::fail(*error_) : status::success(); }

  auto bit(unsigned index, bool one) -> bool
  {
    auto const probability = table_.read(index);
    auto const bound = (range_ >> precision) * probability;
    table_.set({ .index_ = index, .value_ = update(probability, one) });
    if (one) {
      low_ += bound;
      range_ -= bound;
    } else {
      range_ = bound;
    }
    normalize();
    return one;
  }

  auto direct(bool one) -> bool
  {
    range_ >>= 1U;
    if (one) { low_ += range_; }
    normalize();
    return one;
  }

  auto finish() -> status
  {
    for (std::size_t index = 0; index < range_header; ++index) { shift(); }
    flush();
    return result();
  }
};

// A range coder covers one LZMA1 stream or one compressed LZMA2 chunk.
// A new coder can retain the parse history, probabilities and repeat state.
template<class Output> class greedy
{
  range_encoder<Output> range_;
  model model_{};
  std::vector<std::byte> ring_;
  std::vector<std::byte> table_;
  std::vector<std::byte> previous_;

  void code(command item)
  {
    auto next = model_.state_;
    static_cast<void>(transfer(range_, model_, next, item));
    model_.state_ = next;
  }

  void literal_byte(std::byte value)
  {
    auto const recent = model_.state_.recent_.front();
    if (model_.history_.contains(recent) && model_.history_.behind(recent) == value) {
      code({ .distance_ = recent });
    } else {
      code({ .literal_ = value });
    }
    model_.push(value);
  }

  void encode_token(lz77::token token, bytes data)
  {
    if (token.distance_ == 0 || token.distance_ > ring_.size()) {
      for (auto value : data) { literal_byte(value); }
    } else {
      code(
        { .length_ = static_cast<unsigned>(token.length_), .distance_ = static_cast<std::uint32_t>(token.distance_) });
      for (auto value : data) { model_.push(value); }
    }
  }

public:
  explicit greedy(Output output) : range_(output) {}

  void reset_dictionary(properties props)
  {
    ring_.resize(std::min<std::size_t>(props.dictionary_size_, search_window));
    model_.reset_dictionary(ring_);
    previous_.clear();
  }

  void reset_state(properties props)
  {
    table_.resize(probability_bytes(props.lc_ + props.lp_));
    model_.reset_state(props, table_);
    model_.probabilities_.initialize(0, table_.size());
  }

  void restart(Output output) { range_ = range_encoder<Output>{ output }; }

  auto write(bytes input, bool final) -> status
  {
    range_.table_ = model_.probabilities_;
    lz77::bounded_matcher<search_window, max_length> matcher(input, previous_);
    auto remaining = input;
    matcher.parse([&](lz77::token token) -> auto {
      encode_token(token, remaining.first(token.length_));
      remaining = remaining.subspan(token.length_);
    });
    if (!final) {
      auto const prefix = input.last(std::min(input.size(), ring_.size()));
      previous_.assign(prefix.begin(), prefix.end());
    }
    range_.flush();
    return range_.result();
  }

  auto finish(bool marker) -> status
  {
    if (marker) { code({ .length_ = 2, .marker_ = true }); }
    return range_.finish();
  }
};

template<class Output> class writer
{
  raw_stream settings_;
  bool raw_;
  bool marker_;
  Output output_;
  greedy<Output> encoder_;
  std::uint64_t count_{};

public:
  writer(Output output, raw_stream settings, bool raw, bool marker)
    : settings_(settings), raw_(raw), marker_(marker), output_(output), encoder_(output)
  {}

  auto start() -> status
  {
    auto const props = settings_.properties_;
    encoder_.reset_dictionary(props);
    encoder_.reset_state(props);
    if (raw_) { return status::success(); }
    std::array<std::byte, header_size> header{};
    header.front() = pack(props);
    auto const dictionary = support::write_u32_le(props.dictionary_size_);
    auto const size = support::write_le(settings_.size_.value_or(unknown));
    std::ranges::copy(dictionary, std::span(header).subspan(1).begin());
    std::ranges::copy(size, std::span(header).subspan(range_header).begin());
    return output_.write(header);
  }

  auto write(bytes input, bool final) -> status
  {
    count_ += input.size();
    if (settings_.size_ && (count_ > *settings_.size_ || (final && count_ != *settings_.size_))) {
      return status::fail({ errc::invalid_argument, field::plain_size });
    }
    return encoder_.write(input, final);
  }

  auto finish(encode_statistics &stats) -> status
  {
    auto const finished = encoder_.finish(marker_);
    if (finished.has_value()) { stats.frames_ = 1; }
    return finished;
  }
};
}// namespace dacoexec::detail::lzma
#endif
