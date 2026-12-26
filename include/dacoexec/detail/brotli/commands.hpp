//! RFC 7932 sections 4, 5 and 9.3. Commands and dictionary expansion.
#ifndef DACOEXEC_DETAIL_BROTLI_COMMANDS_HPP
#define DACOEXEC_DETAIL_BROTLI_COMMANDS_HPP
#include <dacoexec/detail/brotli/block.hpp>
#include <dacoexec/detail/brotli/dictionary.hpp>

namespace dacoexec::detail::brotli {
struct body
{
  // NOLINTBEGIN(cppcoreguidelines-avoid-const-or-ref-data-members) Borrowed only for one decoder transition.
  input &source_;
  tables scratch_;
  lz::history &history_;
  recent &recent_;
  unsigned &remaining_;

  // NOLINTEND(cppcoreguidelines-avoid-const-or-ref-data-members)

  [[nodiscard]] auto available() const noexcept -> bool
  {
    if (!source_.pages_.output_.empty()) { return true; }
    source_.result_ = outcome::success(step_status::need_output);
    return false;
  }

  void account(unsigned count) const noexcept
  {
    auto &pages = source_.pages_;
    auto &progress = pages.state_.progress_;
    progress.decoded_bytes_ += count;
    progress.delivered_bytes_ += count;
    progress.written_ += count;
    pages.output_ = pages.output_.subspan(count);
    remaining_ -= count;
  }

  void emit(bytes part) const noexcept
  {
    std::ranges::copy(part, source_.pages_.output_.begin());
    for (auto byte : part) { history_.push(byte); }
    account(static_cast<unsigned>(part.size()));
  }
};

class compressed_block
{
  enum class stage : std::uint8_t { header, command, insert, length, literal, distance, extra, match, dictionary };
  stage next_ = stage::header;
  block_header header_{};
  cursor cursor_{};
  lengths codes_{};
  unsigned insert_{};
  unsigned length_{};
  unsigned code_{};
  unsigned distance_{};
  bool implicit_{};
  word word_{};
  std::uint64_t position_{};

  auto read(body block, unsigned category, unsigned &symbol, field item) noexcept -> bool
  {
    auto &selector = header_.selectors_.at(category);
    if (!selector.select(block.source_, block.scratch_, category)) { return false; }
    unsigned context{};
    if (category == literals) { context = literal_context(block.history_, header_.modes_.at(selector.current_)); }
    if (category == distances) { context = std::min(length_ - 2, 3U); }
    auto const tree = header_.tree(block.scratch_, category, context);
    if (!cursor_.read(block.source_, tree, symbol, item)) { return false; }
    selector.used();
    return true;
  }

  void command(body block) noexcept
  {
    unsigned code{};
    if (!read(block, commands, code, field::literal_length)) { return; }
    codes_ = split(code);
    implicit_ = code < implicit_limit;
    next_ = stage::insert;
  }

  void insert(body block) noexcept
  {
    unsigned extra{};
    auto const range = insert_ranges.at(codes_.insert_);
    if (!block.source_.read(range.bits_, extra, field::literal_length)) { return; }
    insert_ = range.base_ + extra;
    if (insert_ > block.remaining_) {
      block.source_.fail(field::literal_length, std::nullopt);
      return;
    }
    next_ = stage::length;
  }

  void length(body block) noexcept
  {
    unsigned extra{};
    auto const range = copy_ranges.at(codes_.copy_);
    if (!block.source_.read(range.bits_, extra, field::match_length)) { return; }
    length_ = range.base_ + extra;
    next_ = insert_ == 0 ? stage::distance : stage::literal;
  }

  void literal(body block) noexcept
  {
    unsigned value{};
    if (!block.available() || !read(block, literals, value, field::body)) { return; }
    auto const byte = static_cast<std::byte>(value);
    block.emit(bytes(&byte, 1));
    if (--insert_ == 0) { next_ = stage::distance; }
  }

  void distance(body block) noexcept
  {
    if (implicit_) {
      code_ = 0;
    } else if (!read(block, distances, code_, field::match_distance)) {
      return;
    }
    next_ = stage::extra;
  }

  void extra(body block) noexcept
  {
    auto const params = header_.parameters_;
    unsigned value{};
    if (!block.source_.read(params.bits(code_), value, field::match_distance)) { return; }
    distance_ =
      code_ < last_codes ? block.recent_.lookup(code_) : params.distance({ .symbol_ = code_, .extra_ = value });
    if (distance_ == 0) {
      block.source_.fail(field::match_distance, std::nullopt);
      return;
    }
    auto const available = static_cast<unsigned>(block.history_.available());
    if (distance_ > available) {
      if (!word_.expand({ .length_ = length_, .index_ = distance_ - available - 1 })) {
        block.source_.fail(field::dictionary, std::nullopt);
        return;
      }
      length_ = static_cast<unsigned>(word_.view().size());
      next_ = stage::dictionary;
    } else {
      if (code_ != 0) { block.recent_.remember(distance_); }
      next_ = stage::match;
    }
    if (length_ > block.remaining_) {
      block.source_.fail(field::match_length, std::nullopt);
      return;
    }
    if (length_ == 0) {
      // An omitted word must at least consume input, never cycle on singleton codes.
      if (position_ == block.source_.position()) {
        block.source_.fail(field::dictionary, std::nullopt);
        return;
      }
      next_ = stage::command;
      position_ = block.source_.position();
    }
  }

  void copy(body block) noexcept
  {
    if (!block.available()) { return; }
    auto const output = block.source_.pages_.output_;
    auto const count = std::min<std::size_t>({ codec::step_slice, output.size(), length_ });
    if (next_ == stage::dictionary) {
      block.emit(word_.view().last(length_).first(count));
    } else {
      auto const moved = block.history_.copy(distance_, output.first(count));
      if (auto const *bad = moved.error_if()) {
        block.source_.result_ = outcome::fail(*bad);
        return;
      }
      block.account(static_cast<unsigned>(count));
    }
    length_ -= static_cast<unsigned>(count);
    if (length_ == 0) {
      next_ = stage::command;
      position_ = block.source_.position();
    }
  }

public:
  void advance(body block) noexcept
  {
    switch (next_) {
    case stage::header:
      if (header_.advance(block.source_, block.scratch_)) {
        next_ = stage::command;
        position_ = block.source_.position();
      }
      break;
    case stage::command:
      command(block);
      break;
    case stage::insert:
      insert(block);
      break;
    case stage::length:
      length(block);
      break;
    case stage::literal:
      literal(block);
      break;
    case stage::distance:
      distance(block);
      break;
    case stage::extra:
      extra(block);
      break;
    case stage::match:
    case stage::dictionary:
      copy(block);
      break;
    }
    if (block.remaining_ == 0) {
      for (auto const &selector : header_.selectors_) {
        if (!selector.complete()) {
          block.source_.fail(field::block_type, std::nullopt);
          return;
        }
      }
    }
  }
};
}// namespace dacoexec::detail::brotli
#endif
