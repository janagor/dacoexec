//! Incremental raw LZMA2 with an externally selected dictionary.
#ifndef DACOEXEC_LZMA2_DECODER_HPP
#define DACOEXEC_LZMA2_DECODER_HPP
#include <dacoexec/detail/codec/step_decoder.hpp>
#include <dacoexec/detail/lz/framing.hpp>
#include <dacoexec/detail/lzma/range.hpp>
#include <dacoexec/detail/lzma2/wire.hpp>// IWYU pragma: export

namespace dacoexec::detail::lzma2 {
class input_stream
{
  using outcome = codec::step_result;
  enum class stage : std::uint8_t { control, header, stored, initialize, range, symbol, emit, finish };
  static constexpr std::size_t stored_header = 3;
  static constexpr std::size_t packed_header = 5;
  static constexpr std::size_t maximum_header = packed_header + 1;
  static constexpr unsigned size_bits = 16;
  static constexpr unsigned packed_bit = 3 * octet;
  static constexpr unsigned property_bit = packed_header * octet;
  static constexpr std::size_t match_slice = 64;
  stage next_ = stage::control;
  limits limits_{};
  std::span<std::byte> workspace_;
  lz::header_bytes<maximum_header> header_{};
  unsigned required_ = dictionary;
  unsigned control_{};
  std::uint64_t start_{};
  std::size_t packed_{};
  std::size_t initialized_{};
  lzma::model model_{};
  lzma::range_decoder range_{};
  lzma::command pending_{};

  static constexpr auto size(bytes data) noexcept -> unsigned
  {
    return 1U + (std::to_integer<unsigned>(data.front()) << octet) + std::to_integer<unsigned>(data.subspan(1).front());
  }

  auto control(decode_progress const &progress) noexcept -> status
  {
    control_ = std::to_integer<unsigned>(header_.bytes_.front());
    start_ = header_.position_;
    if (control_ == 0) {
      next_ = stage::finish;
      return status::success();
    }
    if (progress.blocks_ == limits_.max_chunks_) {
      return status::fail({ errc::capacity_exceeded, field::block_count, start_ });
    }
    if (control_ == copy_reset || control_ >= dictionary) {
      model_.reset_dictionary(workspace_.first(limits_.dictionary_size_));
      required_ = properties;
    } else if (control_ == copy ? required_ == dictionary : control_ < required_) {
      return status::fail({ errc::invalid_payload, field::block_type, start_ });
    }
    next_ = stage::header;
    return status::success();
  }

  auto configure(decode_progress &progress) noexcept -> status
  {
    auto const data = bytes(header_.bytes_);
    auto plain = size(data.subspan(1));
    if (control_ >= carry) {
      plain += (control_ & high_mask) << size_bits;
      packed_ = size(data.subspan(stored_header));
      if (packed_ < lzma::range_header) {
        return status::fail({ errc::invalid_payload, field::payload_size, start_ + packed_bit });
      }
      next_ = stage::range;
      if (control_ >= state) {
        auto props = model_.props_;
        if (control_ >= properties) {
          props = lzma::unpack(data.back(), limits_.dictionary_size_);
          if (!supported(props)) {
            return status::fail({ errc::invalid_payload, field::flags, start_ + property_bit });
          }
        }
        model_.reset_state(props, workspace_.subspan(limits_.dictionary_size_));
        initialized_ = 0;
        next_ = stage::initialize;
      }
      required_ = carry;
    } else {
      // Control 02 contributes history without modifying a live model.
      // Control 01 already marked the properties as required.
      next_ = stage::stored;
    }
    if (plain > limits_.max_output_bytes_ - progress.reserved_bytes_) {
      return status::fail({ errc::output_limit_exceeded, field::plain_size, start_ + octet });
    }
    progress.reserved_bytes_ += plain;
    return status::success();
  }

  [[nodiscard]] auto header_size() const noexcept -> std::size_t
  {
    if (next_ == stage::control) { return 1; }
    if (next_ == stage::range) { return lzma::range_header; }
    if (control_ < carry) { return stored_header; }
    return control_ < properties ? packed_header : maximum_header;
  }

  [[nodiscard]] auto available(codec::step_io const &pages) const noexcept -> std::size_t
  {
    auto const left = limits_.max_input_bytes_ - pages.state_.progress_.input_bytes_;
    return static_cast<std::size_t>(std::min<std::uint64_t>(pages.input_.size(), left));
  }

  static auto missing(codec::step_io const &pages) noexcept -> outcome
  {
    if (!pages.input_.empty()) { return outcome::fail({ errc::input_limit_exceeded, field::input }); }
    return pages.missing(errc::truncated_input, field::input);
  }

  auto receive(codec::step_io &pages) noexcept -> outcome
  {
    auto const count = available(pages);
    if (count == 0) { return missing(pages); }
    auto const required = header_size();
    auto const moved = header_.take(pages, header_.filled_ + std::min(count, required - header_.filled_));
    if (!moved.has_value() || header_.filled_ != required) { return lz::transition(moved); }
    if (next_ == stage::control) { return lz::transition(control(pages.state_.progress_)); }
    header_.filled_ = 0;
    if (next_ == stage::header) { return lz::transition(configure(pages.state_.progress_)); }
    packed_ -= lzma::range_header;
    next_ = stage::symbol;
    return lz::transition(range_.start(bytes(header_.bytes_).first<lzma::range_header>(), header_.position_));
  }

  auto symbol(codec::step_io &pages) noexcept -> outcome
  {
    auto const count = std::min(packed_, available(pages));
    auto data = pages.input_.first(count);
    auto const ready = range_.next(model_, data, pending_);
    auto const used = count - data.size();
    auto const moved = pages.consume(used);
    if (auto const *error = moved.error_if()) { return outcome::fail(*error); }
    packed_ -= used;
    if (auto const *error = ready.error_if()) { return outcome::fail(*error); }
    if (!*ready.value_if()) {
      if (packed_ == 0) { return outcome::fail({ errc::invalid_payload, field::payload_size, start_ + packed_bit }); }
      return missing(pages);
    }
    auto const &progress = pages.state_.progress_;
    if (pending_.marker_) { return outcome::fail({ errc::invalid_payload, field::end_of_stream }); }
    if (pending_.length_ > progress.reserved_bytes_ - progress.decoded_bytes_) {
      return outcome::fail({ errc::invalid_payload, field::plain_size, start_ + octet });
    }
    if (pending_.distance_ != 0 && !model_.history_.contains(pending_.distance_)) {
      return outcome::fail({ errc::invalid_payload, field::match_distance });
    }
    next_ = stage::emit;
    return outcome::success(step_status::yielded);
  }

  auto emit(codec::step_io &pages) noexcept -> outcome
  {
    auto &progress = pages.state_.progress_;
    auto const stored = next_ == stage::stored;
    if (stored && available(pages) == 0) { return missing(pages); }
    if (pages.output_.empty()) { return outcome::success(step_status::need_output); }
    std::size_t const remaining = static_cast<unsigned>(progress.reserved_bytes_ - progress.decoded_bytes_);
    auto const count = stored ? std::min({ codec::step_slice, available(pages), pages.output_.size(), remaining })
                              : std::min<std::size_t>({ match_slice, pages.output_.size(), pending_.length_ });
    auto const part = pages.output_.first(count);
    if (stored) {
      auto const data = pages.input_.first(count);
      auto const moved = pages.consume(count);
      if (!moved.has_value()) { return lz::transition(moved); }
      std::ranges::copy(data, part.begin());
      for (auto value : part) { model_.push(value); }
    } else {
      auto const copied = pending_.emit(model_, part);
      if (!copied.has_value()) { return lz::transition(copied); }
      if (pending_.length_ == 0) { next_ = stage::symbol; }
    }
    progress.decoded_bytes_ += count;
    progress.delivered_bytes_ += count;
    progress.written_ += count;
    pages.output_ = pages.output_.subspan(count);
    if (count == remaining) {
      if (!stored && packed_ != 0) {
        return outcome::fail({ errc::invalid_payload, field::payload_size, start_ + packed_bit });
      }
      if (!stored && !range_.finished()) { return outcome::fail({ errc::invalid_payload, field::entropy_state }); }
      ++progress.blocks_;
      next_ = stage::control;
    }
    return outcome::success(step_status::yielded);
  }

public:
  using limits_type = limits;

  [[nodiscard]] static constexpr auto workspace_size(limits policy = {}) noexcept -> std::size_t
  {
    constexpr auto table = lzma::probability_bytes(context_bits);
    if (policy.dictionary_size_ < lzma::minimum_dictionary
        || static_cast<std::size_t>(policy.dictionary_size_) > std::numeric_limits<std::size_t>::max() - table) {
      return 0;
    }
    return policy.dictionary_size_ + table;
  }

  auto start(limits policy, std::span<std::byte> workspace) noexcept -> status
  {
    if (policy.dictionary_size_ < lzma::minimum_dictionary) {
      return status::fail({ errc::invalid_argument, field::dictionary });
    }
    auto const size = workspace_size(policy);
    if (size == 0) { return status::fail({ errc::numeric_overflow, field::workspace }); }
    if (workspace.size() < size) { return status::fail({ errc::capacity_exceeded, field::workspace }); }
    limits_ = policy;
    workspace_ = workspace.first(size);
    return status::success();
  }

  // XZ owns all bytes beyond the zero control. Only raw streams require EOF here.
  auto advance(codec::step_io &pages, bool embedded = false) noexcept -> outcome
  {
    switch (next_) {
    case stage::control:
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
    case stage::stored:
    case stage::emit:
      return emit(pages);
    case stage::finish:
      if (!embedded) {
        if (!pages.input_.empty()) {
          return outcome::fail({ errc::invalid_payload, field::end_of_stream, pages.state_.progress_.bit_offset_ });
        }
        if (!pages.state_.final_) { return outcome::success(step_status::need_input); }
      }
      pages.state_.progress_.frames_ = 1;
      return outcome::success(step_status::done);
    }
    return outcome::fail({ errc::invalid_state, field::session });
  }
};
}// namespace dacoexec::detail::lzma2

namespace dacoexec::lzma2 {
inline constexpr unsigned decoder_revision = 1;
using decoder = detail::codec::step_decoder<detail::lzma2::input_stream>;
}// namespace dacoexec::lzma2
#endif
