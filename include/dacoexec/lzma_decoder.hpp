//! Incremental raw LZMA1 and .lzma decoding with caller-owned models and history.
#ifndef DACOEXEC_LZMA_DECODER_HPP
#define DACOEXEC_LZMA_DECODER_HPP
#include <dacoexec/detail/codec/step_decoder.hpp>
#include <dacoexec/detail/lz/framing.hpp>
#include <dacoexec/detail/lzma/model.hpp>// IWYU pragma: export
#include <dacoexec/detail/lzma/range.hpp>

namespace dacoexec::detail::lzma {
using dacoexec::lzma::limits;
using dacoexec::lzma::end_marker;
using dacoexec::lzma::raw_stream;

class input_stream
{
  using outcome = codec::step_result;
  enum class stage : std::uint8_t { header, initialize, range, symbol, emit, finish };
  stage next_ = stage::header;
  limits limits_{};
  std::span<std::byte> workspace_;
  std::optional<std::uint64_t> size_ = std::nullopt;
  lz::header_bytes<header_size> header_{};
  model model_{};
  std::size_t initialized_{};
  range_decoder range_{};
  command pending_{};
  static constexpr unsigned dictionary_bit = octet;
  static constexpr unsigned size_bit = 5 * octet;

  [[nodiscard]] auto size_offset() const noexcept -> std::optional<std::uint64_t>
  { return limits_.raw_ ? std::nullopt : std::optional<std::uint64_t>{ size_bit }; }

  auto configure(raw_stream settings) noexcept -> status
  {
    auto const props = settings.properties_;
    auto const raw = limits_.raw_.has_value();
    if (!valid(props)) {
      return status::fail({ raw ? errc::invalid_argument : errc::invalid_archive,
        field::flags,
        raw ? std::nullopt : std::optional<std::uint64_t>{ 0 } });
    }
    if (props.lc_ + props.lp_ > limits_.max_context_bits_) {
      return status::fail(
        { errc::capacity_exceeded, field::flags, raw ? std::nullopt : std::optional<std::uint64_t>{ 0 } });
    }
    if (props.dictionary_size_ > limits_.max_dictionary_bytes_) {
      return status::fail({ errc::capacity_exceeded,
        field::dictionary,
        raw ? std::nullopt : std::optional<std::uint64_t>{ dictionary_bit } });
    }
    size_ = settings.size_;
    if (!size_ && limits_.marker_ == end_marker::forbidden) {
      return status::fail({ raw ? errc::invalid_argument : errc::invalid_archive, field::plain_size, size_offset() });
    }
    if (size_ && *size_ > limits_.max_output_bytes_) {
      return status::fail({ errc::output_limit_exceeded, field::plain_size, size_offset() });
    }
    model_.reset_dictionary(workspace_.first(props.dictionary_size_));
    model_.reset_state(props, workspace_.subspan(limits_.max_dictionary_bytes_));
    next_ = stage::initialize;
    return status::success();
  }

  auto parse() noexcept -> status
  {
    auto const data = std::span(header_.bytes_);
    auto const props = unpack(data.front(), support::read_u32_le(data.subspan<1, 4>()));
    auto const size = support::read_le<std::uint64_t>(data.subspan<range_header>());
    header_.filled_ = 0;
    return configure(
      { .properties_ = props, .size_ = size == unknown ? std::nullopt : std::optional<std::uint64_t>{ size } });
  }

  auto receive(codec::step_io &pages) noexcept -> outcome
  {
    if (pages.input_.empty()) { return pages.missing(errc::truncated_input, field::input); }
    auto const left = limits_.max_input_bytes_ - pages.state_.progress_.input_bytes_;
    if (left == 0) { return outcome::fail({ errc::input_limit_exceeded, field::input }); }
    auto const required = next_ == stage::header ? header_size : range_header;
    auto const count = std::min<std::uint64_t>(left, required - header_.filled_);
    auto const moved = header_.take(pages, header_.filled_ + static_cast<std::size_t>(count));
    if (!moved.has_value() || header_.filled_ != required) { return lz::transition(moved); }
    if (next_ == stage::header) { return lz::transition(parse()); }
    next_ = stage::symbol;
    return lz::transition(range_.start(bytes(header_.bytes_).first<range_header>(), header_.position_));
  }

  auto reserve(decode_progress &progress) noexcept -> status
  {
    if (pending_.marker_) {
      if (size_ && progress.reserved_bytes_ != *size_) {
        return status::fail({ errc::invalid_payload, field::plain_size, size_offset() });
      }
      // The all-ones distance identifies the end marker independently of its length.
      if (!range_.finished()) { return status::fail({ errc::invalid_payload, field::end_of_stream }); }
      next_ = stage::finish;
      return status::success();
    }
    if (pending_.distance_ != 0 && !model_.history_.contains(pending_.distance_)) {
      return status::fail({ errc::invalid_payload, field::match_distance });
    }
    if (size_ && pending_.length_ > *size_ - progress.reserved_bytes_) {
      return status::fail({ errc::invalid_payload, field::plain_size, size_offset() });
    }
    if (pending_.length_ > limits_.max_output_bytes_ - progress.reserved_bytes_) {
      return status::fail({ errc::output_limit_exceeded, field::output });
    }
    progress.reserved_bytes_ += pending_.length_;
    next_ = stage::emit;
    return status::success();
  }

  auto symbol(codec::step_io &pages) noexcept -> outcome
  {
    auto &progress = pages.state_.progress_;
    if (size_ && *size_ == progress.decoded_bytes_ && limits_.marker_ != end_marker::required) {
      if (range_.finished()) {
        next_ = stage::finish;
        return outcome::success(step_status::yielded);
      }
      if (limits_.marker_ == end_marker::forbidden) {
        return outcome::fail({ errc::invalid_payload, field::end_of_stream });
      }
    }
    auto const left = limits_.max_input_bytes_ - progress.input_bytes_;
    auto const count = static_cast<std::size_t>(std::min<std::uint64_t>(pages.input_.size(), left));
    auto available = pages.input_.first(count);
    auto const ready = range_.next(model_, available, pending_);
    auto const moved = pages.consume(count - available.size());
    if (auto const *error = moved.error_if()) { return outcome::fail(*error); }
    if (auto const *error = ready.error_if()) { return outcome::fail(*error); }
    if (!*ready.value_if()) {
      if (!pages.input_.empty()) { return outcome::fail({ errc::input_limit_exceeded, field::input }); }
      return pages.missing(errc::truncated_input, field::input);
    }
    return lz::transition(reserve(progress));
  }

  auto emit(codec::step_io &pages) noexcept -> outcome
  {
    if (pages.output_.empty()) { return outcome::success(step_status::need_output); }
    constexpr std::size_t slice = 64;
    auto const count = std::min<std::size_t>({ pending_.length_, pages.output_.size(), slice });
    auto const part = pages.output_.first(count);
    if (pending_.distance_ == 0) {
      part.front() = pending_.literal_;
      model_.push(pending_.literal_);
    } else {
      auto const copied = model_.history_.copy(pending_.distance_, part);
      if (!copied.has_value()) { return lz::transition(copied); }
      model_.position_ += static_cast<unsigned>(count);
    }
    auto &progress = pages.state_.progress_;
    progress.decoded_bytes_ += count;
    progress.delivered_bytes_ += count;
    progress.written_ += count;
    pages.output_ = pages.output_.subspan(count);
    pending_.length_ -= static_cast<unsigned>(count);
    if (pending_.length_ == 0) { next_ = stage::symbol; }
    return outcome::success(step_status::yielded);
  }

public:
  using limits_type = limits;

  [[nodiscard]] static constexpr auto workspace_size(limits const &policy = {}) noexcept -> std::size_t
  {
    if (policy.max_context_bits_ > max_context || policy.max_dictionary_bytes_ < minimum_dictionary) { return 0; }
    auto const tables = probability_bytes(policy.max_context_bits_);
    if (policy.max_dictionary_bytes_ > std::numeric_limits<std::size_t>::max() - tables) { return 0; }
    return policy.max_dictionary_bytes_ + tables;
  }

  auto start(limits const &policy, std::span<std::byte> workspace) noexcept -> status
  {
    if (policy.max_context_bits_ > max_context || policy.max_dictionary_bytes_ < minimum_dictionary
        || policy.marker_ > end_marker::forbidden) {
      return status::fail({ errc::invalid_argument, field::limits });
    }
    auto const size = workspace_size(policy);
    if (size == 0) { return status::fail({ errc::numeric_overflow, field::workspace }); }
    if (workspace.size() < size) { return status::fail({ errc::capacity_exceeded, field::workspace }); }
    limits_ = policy;
    workspace_ = workspace.first(size);
    return policy.raw_ ? configure(*policy.raw_) : status::success();
  }

  auto advance(codec::step_io &pages) noexcept -> outcome
  {
    switch (next_) {
    case stage::header:
    case stage::range:
      return receive(pages);
    case stage::initialize: {
      auto const size = model_.probabilities_.bytes_.size();
      auto const count = std::min(size - initialized_, codec::step_slice);
      model_.probabilities_.initialize(initialized_, count);
      initialized_ += count;
      if (initialized_ == size) { next_ = stage::range; }
      return outcome::success(step_status::yielded);
    }
    case stage::symbol:
      return symbol(pages);
    case stage::emit:
      return emit(pages);
    case stage::finish:
      if (!pages.input_.empty()) {
        return outcome::fail({ errc::invalid_payload, field::end_of_stream, pages.state_.progress_.bit_offset_ });
      }
      if (!pages.state_.final_) { return outcome::success(step_status::need_input); }
      pages.state_.progress_.frames_ = 1;
      return outcome::success(step_status::done);
    }
    return outcome::fail({ errc::invalid_state, field::session });
  }
};
}// namespace dacoexec::detail::lzma

namespace dacoexec::lzma {
inline constexpr unsigned decoder_revision = 1;
using decoder = detail::codec::step_decoder<detail::lzma::input_stream>;
}// namespace dacoexec::lzma
#endif
