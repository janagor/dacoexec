//! Strict single-stream Brotli with caller-owned history and prefix tables.
#ifndef DACOEXEC_BROTLI_DECODER_HPP
#define DACOEXEC_BROTLI_DECODER_HPP
#include <dacoexec/detail/brotli/commands.hpp>
#include <dacoexec/detail/brotli/wire.hpp>// IWYU pragma: export
#include <dacoexec/detail/codec/step_decoder.hpp>

namespace dacoexec::detail::brotli {
class input_stream
{
  enum class stage : std::uint8_t {
    window,
    large,
    small,
    last,
    empty,
    nibbles,
    length,
    kind,
    reserved,
    skip_width,
    skip_length,
    skip,
    stored,
    compressed,
    finish
  };
  stage next_ = stage::window;
  limits limits_{};
  storage workspace_;
  lz::history history_{};
  reader bits_{};
  recent distances_{};
  tables scratch_{};
  compressed_block block_{};
  bool last_{};
  unsigned width_{};
  unsigned remaining_{};
  std::uint64_t position_{};
  static constexpr unsigned nibble = 4;
  static constexpr unsigned middle_window = 16;
  static constexpr unsigned large_window = 17;

  void select(input &source, unsigned exponent) noexcept
  {
    if (exponent > limits_.max_window_bits_) {
      source.fail(field::window, 0, errc::capacity_exceeded);
      return;
    }
    history_.reset(workspace_.first(window(exponent)));
    next_ = stage::last;
  }

  static auto align(input &source) noexcept -> bool
  {
    if (source.bits_.alignment() != 0) {
      source.fail(field::padding, source.position());
      return false;
    }
    auto const moved = source.bits_.align(source.pages_);
    if (auto const *bad = moved.error_if()) {
      source.result_ = outcome::fail(*bad);
      return false;
    }
    return true;
  }

  void end(input &source) noexcept
  {
    if (last_ && !align(source)) { return; }
    ++source.pages_.state_.progress_.blocks_;
    next_ = last_ ? stage::finish : stage::last;
  }

  void skip(input &source, unsigned count) noexcept
  {
    if (count > limits_.max_metadata_bytes_) {
      source.fail(field::extra, position_, errc::capacity_exceeded);
      return;
    }
    if (!align(source)) { return; }
    limits_.max_metadata_bytes_ -= count;
    remaining_ = count;
    next_ = stage::skip;
    if (count == 0) { end(source); }
  }

  void copy(input &source) noexcept
  {
    auto &pages = source.pages_;
    if (pages.input_.empty()) {
      source.result_ = pages.missing(errc::truncated_input, field::input);
      return;
    }
    auto count = std::min<std::size_t>({ codec::step_slice, pages.input_.size(), remaining_ });
    if (next_ == stage::stored) {
      count = std::min(count, pages.output_.size());
      if (count == 0) {
        source.result_ = outcome::success(step_status::need_output);
        return;
      }
    }
    auto const part = pages.input_.first(count);
    auto const moved = pages.consume(count);
    if (auto const *bad = moved.error_if()) {
      source.result_ = outcome::fail(*bad);
      return;
    }
    if (next_ == stage::stored) {
      auto const output = pages.drain(part);
      if (auto const *bad = output.error_if()) {
        source.result_ = outcome::fail(*bad);
        return;
      }
      for (auto value : part) { history_.push(value); }
      pages.state_.progress_.decoded_bytes_ += count;
    }
    remaining_ -= static_cast<unsigned>(count);
    if (remaining_ == 0) { end(source); }
  }

  void compressed(input &source) noexcept
  {
    block_.advance({ .source_ = source,
      .scratch_ = scratch_,
      .history_ = history_,
      .recent_ = distances_,
      .remaining_ = remaining_ });
    if (remaining_ == 0 && source.result_.has_value()) { end(source); }
  }

  void length(input &source) noexcept
  {
    unsigned number{};
    if (!source.read(width_, number, field::plain_size)) { return; }
    if (width_ > middle_window && (number >> (width_ - nibble)) == 0) {
      source.fail(field::plain_size, position_);
      return;
    }
    remaining_ = number + 1;
    auto &progress = source.pages_.state_.progress_;
    if (remaining_ > limits_.max_output_bytes_ - progress.reserved_bytes_) {
      source.fail(field::plain_size, position_, errc::output_limit_exceeded);
      return;
    }
    progress.reserved_bytes_ += remaining_;
    next_ = stage::kind;
  }

  void read_window(input &source) noexcept
  {
    unsigned value{};
    if (!source.read(next_ == stage::window ? 1 : 3, value, field::window)) { return; }
    if (next_ == stage::window) {
      if (value == 0) {
        select(source, middle_window);
      } else {
        next_ = stage::large;
      }
    } else if (next_ == stage::large) {
      if (value == 0) {
        next_ = stage::small;
      } else {
        select(source, large_window + value);
      }
    } else if (value == 1) {
      source.fail(field::window, 0, errc::unsupported_coder);
    } else {
      select(source, value == 0 ? large_window : octet + value);
    }
  }

  void read_metadata(input &source) noexcept
  {
    unsigned value{};
    if (next_ == stage::reserved) {
      if (!source.read(1, value, field::reserved)) { return; }
      if (value != 0) {
        source.fail(field::reserved, position_);
        return;
      }
      next_ = stage::skip_width;
    } else if (next_ == stage::skip_width) {
      if (!source.read(2, value, field::extra)) { return; }
      width_ = value * octet;
      position_ = source.position();
      if (width_ == 0) {
        skip(source, 0);
      } else {
        next_ = stage::skip_length;
      }
    } else if (source.read(width_, value, field::extra)) {
      if (width_ > octet && (value >> (width_ - octet)) == 0) {
        source.fail(field::extra, position_);
        return;
      }
      skip(source, value + 1);
    }
  }

  void flags(input &source) noexcept
  {
    unsigned value{};
    if (next_ == stage::last) {
      if (source.pages_.state_.progress_.blocks_ == limits_.max_blocks_) {
        source.fail(field::block_count, source.position(), errc::capacity_exceeded);
        return;
      }
      if (!source.read(1, value, field::flags)) { return; }
      last_ = value != 0;
      next_ = last_ ? stage::empty : stage::nibbles;
    } else if (next_ == stage::empty) {
      if (!source.read(1, value, field::flags)) { return; }
      if (value == 0) {
        next_ = stage::nibbles;
      } else {
        end(source);
      }
    } else if (source.read(2, value, field::plain_size)) {
      width_ = (nibble + value) * nibble;
      position_ = source.position();
      next_ = value == 3 ? stage::reserved : stage::length;
    }
  }

  void advance_field(input &source) noexcept
  {
    unsigned value{};
    switch (next_) {
    case stage::window:
    case stage::large:
    case stage::small:
      read_window(source);
      break;
    case stage::last:
    case stage::empty:
    case stage::nibbles:
      flags(source);
      break;
    case stage::length:
      length(source);
      break;
    case stage::kind:
      if (!last_ && !source.read(1, value, field::block_type)) { return; }
      if (value != 0) {
        if (align(source)) { next_ = stage::stored; }
      } else {
        block_ = {};
        next_ = stage::compressed;
      }
      break;
    case stage::reserved:
    case stage::skip_width:
    case stage::skip_length:
      read_metadata(source);
      break;
    case stage::skip:
    case stage::stored:
      copy(source);
      break;
    case stage::compressed:
      compressed(source);
      break;
    case stage::finish:
      if (!source.pages_.input_.empty()) {
        source.fail(field::end_of_stream, source.position());
        return;
      }
      if (!source.pages_.state_.final_) {
        source.result_ = outcome::success(step_status::need_input);
        return;
      }
      source.pages_.state_.progress_.frames_ = 1;
      source.result_ = outcome::success(step_status::done);
      break;
    }
  }

public:
  using limits_type = limits;

  [[nodiscard]] static constexpr auto workspace_size(limits policy = {}) noexcept -> std::size_t
  {
    if (policy.max_window_bits_ < min_window || policy.max_window_bits_ > max_window || policy.max_trees_ == 0
        || policy.max_trees_ > max_trees) {
      return 0;
    }
    return window(policy.max_window_bits_) + tables::size(policy.max_trees_);
  }

  auto start(limits policy, storage workspace) noexcept -> status
  {
    auto const size = workspace_size(policy);
    if (size == 0) { return status::fail({ errc::invalid_argument, field::limits }); }
    if (workspace.size() < size) { return status::fail({ errc::capacity_exceeded, field::workspace }); }
    limits_ = policy;
    workspace_ = workspace.first(size);
    scratch_ = { .workspace_ = workspace_.subspan(window(policy.max_window_bits_)), .limit_ = policy.max_trees_ };
    return status::success();
  }

  auto advance(codec::step_io &pages) noexcept -> outcome
  {
    auto const original = pages.input_;
    auto const left = limits_.max_input_bytes_ - pages.state_.progress_.input_bytes_;
    auto const count = static_cast<std::size_t>(std::min<std::uint64_t>(original.size(), left));
    auto const clipped = count < original.size();
    if (clipped && next_ == stage::finish) { return outcome::fail({ errc::input_limit_exceeded, field::input }); }
    pages.input_ = original.first(count);
    auto const final = pages.state_.final_;
    if (clipped) { pages.state_.final_ = false; }
    input source{ .pages_ = pages, .bits_ = bits_ };
    advance_field(source);
    pages.state_.final_ = final;
    pages.input_ = original.subspan(count - pages.input_.size());
    if (clipped && source.result_.has_value() && *source.result_.value_if() == step_status::need_input) {
      return outcome::fail({ errc::input_limit_exceeded, field::input });
    }
    return source.result_;
  }
};
}// namespace dacoexec::detail::brotli

namespace dacoexec::brotli {
inline constexpr unsigned decoder_revision = 1;
using decoder = detail::codec::step_decoder<detail::brotli::input_stream>;
}// namespace dacoexec::brotli
#endif
