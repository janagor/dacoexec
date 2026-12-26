//! RFC 7932 sections 6, 7 and 9.2. Type switches, context maps and prefix groups.
#ifndef DACOEXEC_DETAIL_BROTLI_BLOCK_HPP
#define DACOEXEC_DETAIL_BROTLI_BLOCK_HPP
#include <dacoexec/detail/brotli/prefix.hpp>
#include <dacoexec/detail/mtf/list.hpp>

namespace dacoexec::detail::brotli {
struct tables
{
  static constexpr unsigned auxiliary = (fields * 2) + 1;
  static constexpr unsigned maps = (literal_contexts + distance_contexts) * max_trees;
  storage workspace_;
  unsigned limit_{};

  static constexpr auto size(unsigned limit) noexcept -> std::size_t
  { return maps + (table::extent * (auxiliary + (fields * limit))); }

  [[nodiscard]] auto slot(unsigned index) const noexcept -> table
  { return { workspace_.subspan(maps + (index * table::extent), table::extent) }; }

  [[nodiscard]] auto group(unsigned category, unsigned index) const noexcept -> table
  { return slot(auxiliary + (category * limit_) + index); }
};

// The variable-width integer common to block type counts and tree counts.
struct number
{
  enum class stage : std::uint8_t { first, width, extra };
  stage next_ = stage::first;
  unsigned width_{};

  auto read(input &source, unsigned &count) noexcept -> bool
  {
    unsigned value{};
    if (next_ == stage::first) {
      if (!source.read(1, value, field::table_count)) { return false; }
      if (value == 0) {
        count = 1;
        return true;
      }
      next_ = stage::width;
    }
    if (next_ == stage::width) {
      if (!source.read(3, width_, field::table_count)) { return false; }
      next_ = stage::extra;
    }
    if (!source.read(width_, value, field::table_count)) { return false; }
    count = 1 + (1U << width_) + value;
    next_ = stage::first;
    return true;
  }
};

struct selector
{
  enum class stage : std::uint8_t { type, count, extra };
  stage next_ = stage::count;
  unsigned types_ = 1;
  unsigned current_{};
  unsigned previous_ = 1;
  unsigned remaining_{};
  unsigned code_{};
  std::array<bool, max_trees> seen_{ true };
  cursor cursor_{};

  [[nodiscard]] auto complete() const noexcept -> bool
  {
    return std::ranges::all_of(std::span(seen_).first(types_), [](bool present) -> bool { return present; });
  }

  auto select(input &source, tables scratch, unsigned category) noexcept -> bool
  {
    if (types_ == 1 || remaining_ != 0) { return true; }
    if (next_ == stage::type) {
      if (!cursor_.read(source, scratch.slot(2 * category), code_, field::block_type)) { return false; }
      auto const last = current_;
      if (code_ == 0) {
        current_ = previous_;
      } else if (code_ == 1) {
        current_ = (last + 1) % types_;
      } else {
        current_ = code_ - 2;
      }
      seen_.at(current_) = true;
      previous_ = last;
      next_ = stage::count;
    }
    if (next_ == stage::count) {
      if (!cursor_.read(source, scratch.slot((2 * category) + 1), code_, field::block_count)) { return false; }
      next_ = stage::extra;
    }
    unsigned extra{};
    auto const range = count_ranges.at(code_);
    if (!source.read(range.bits_, extra, field::block_count)) { return false; }
    remaining_ = range.base_ + extra;
    next_ = stage::type;
    return true;
  }

  void used() noexcept
  {
    if (types_ > 1) { --remaining_; }
  }
};

class context_map
{
  enum class stage : std::uint8_t { flag, length, prefix, symbol, extra, run, transform, check, done };
  stage next_ = stage::flag;
  unsigned run_{};
  unsigned repeat_{};
  unsigned code_{};
  unsigned index_{};
  unsigned transform_{};
  unsigned distinct_{};
  std::array<bool, max_trees> seen_{};
  mtf::list list_;
  cursor cursor_{};

  // A single zero run or a singleton prefix can cover all 16,384
  // literal contexts. Never expand more than one normal work slice.
  void fill(storage map, unsigned value) noexcept
  {
    auto const count = std::min(run_, static_cast<unsigned>(codec::step_slice));
    std::ranges::fill(map.subspan(index_, count), static_cast<std::byte>(value));
    index_ += count;
    run_ -= count;
    if (run_ == 0) { next_ = index_ == map.size() ? stage::transform : stage::symbol; }
  }

  void run(input &source, storage map) noexcept
  {
    unsigned extra{};
    if (!source.read(code_, extra, field::selector)) { return; }
    run_ = (1U << code_) + extra;
    if (run_ > map.size() - index_) {
      source.fail(field::selector, std::nullopt);
      return;
    }
    next_ = stage::run;
  }

  void check(input &source, storage map, unsigned trees) noexcept
  {
    constexpr unsigned batch = 16;
    auto const chunk = map.subspan(index_).first(std::min<std::size_t>(batch, map.size() - index_));
    for (auto &value : chunk) {
      if (transform_ != 0) { value = list_.decode(value); }
      auto &seen = seen_.at(std::to_integer<unsigned>(value));
      if (!seen) {
        ++distinct_;
        seen = true;
      }
      ++index_;
    }
    if (index_ != map.size()) { return; }
    if (distinct_ != trees) {
      source.fail(field::selector, std::nullopt);
      return;
    }
    next_ = stage::done;
  }

  void symbol(input &source, storage map, table tree) noexcept
  {
    if (!cursor_.read(source, tree, code_, field::selector)) { return; }
    if (code_ == 0 || code_ > repeat_) {
      if (tree.get(0) == 0) {
        map.subspan(index_++).front() = static_cast<std::byte>(code_ == 0 ? 0 : code_ - repeat_);
        if (index_ == map.size()) { next_ = stage::transform; }
      } else {
        run_ = static_cast<unsigned>(map.size() - index_);
        next_ = stage::run;
      }
    } else {
      next_ = stage::extra;
    }
  }

public:
  auto advance(input &source, storage map, table tree, unsigned trees, prefix_reader &prefix) noexcept -> bool
  {
    unsigned value{};
    switch (next_) {
    case stage::flag:
      if (source.read(1, value, field::selector)) {
        next_ = value == 0 ? stage::prefix : stage::length;
        if (value == 0) { prefix.reset(trees); }
      }
      break;
    case stage::length:
      if (source.read(4, value, field::selector)) {
        repeat_ = 1 + value;
        prefix.reset(trees + repeat_);
        next_ = stage::prefix;
      }
      break;
    case stage::prefix:
      if (prefix.advance(source, tree)) { next_ = stage::symbol; }
      break;
    case stage::symbol:
      symbol(source, map, tree);
      break;
    case stage::extra:
      run(source, map);
      break;
    case stage::run:
      fill(map, code_ <= repeat_ ? 0 : code_ - repeat_);
      break;
    case stage::transform:
      if (source.read(1, transform_, field::selector)) {
        index_ = 0;
        next_ = stage::check;
      }
      break;
    case stage::check:
      check(source, map, trees);
      break;
    case stage::done:
      break;
    }
    return next_ == stage::done;
  }
};

class block_header
{
  enum class stage : std::uint8_t { types, type_tree, count_tree, first, parameters, mode, trees, map, group, done };
  stage next_ = stage::types;
  number count_{};
  unsigned category_{};
  unsigned index_{};
  std::array<unsigned, fields> trees_{};
  prefix_reader prefix_{};
  context_map map_{};

  void next_category() noexcept { next_ = ++category_ == fields ? stage::parameters : stage::types; }

  void types(input &source, tables scratch) noexcept
  {
    auto &selector = selectors_.at(category_);
    if (!count_.read(source, selector.types_)) { return; }
    if (category_ == commands) {
      if (selector.types_ > scratch.limit_) {
        source.fail(field::table_count, std::nullopt, errc::capacity_exceeded);
        return;
      }
      trees_.at(commands) = selector.types_;
    }
    if (selector.types_ == 1) {
      next_category();
      return;
    }
    prefix_.reset(selector.types_ + 2);
    next_ = stage::type_tree;
  }

  void next_map() noexcept
  {
    if (category_ == literals) {
      category_ = distances;
      next_ = stage::trees;
      return;
    }
    category_ = literals;
    index_ = 0;
    prefix_.reset(literal_codes);
    next_ = stage::group;
  }

  void trees(input &source, tables scratch) noexcept
  {
    auto &total = trees_.at(category_);
    if (!count_.read(source, total)) { return; }
    if (total > scratch.limit_) {
      source.fail(field::table_count, std::nullopt, errc::capacity_exceeded);
      return;
    }
    if (total == 1) {
      next_map();
      return;
    }
    map_ = {};
    next_ = stage::map;
  }

  void group(input &source, tables scratch) noexcept
  {
    if (!prefix_.advance(source, scratch.group(category_, index_))) { return; }
    if (++index_ == trees_.at(category_)) {
      index_ = 0;
      if (++category_ == fields) {
        next_ = stage::done;
        return;
      }
    }
    std::array<unsigned, fields> const sizes{ literal_codes, command_codes, parameters_.alphabet() };
    prefix_.reset(sizes.at(category_));
  }

  [[nodiscard]] auto context_values(tables scratch, unsigned category) const noexcept -> storage
  {
    auto const workspace = scratch.workspace_;
    std::size_t const types = selectors_.at(category).types_;
    if (category == literals) { return workspace.first(types * literal_contexts); }
    return workspace.subspan(std::size_t{ literal_contexts } * max_trees, types * distance_contexts);
  }

  void contexts(input &source, tables scratch) noexcept
  {
    auto const map = context_values(scratch, category_);
    if (map_.advance(source, map, scratch.slot(fields * 2), trees_.at(category_), prefix_)) { next_map(); }
  }

public:
  std::array<selector, fields> selectors_{};
  std::array<unsigned, max_trees> modes_{};
  distance_parameters parameters_{};

  [[nodiscard]] auto tree(tables scratch, unsigned category, unsigned context) const noexcept -> table
  {
    auto const &selector = selectors_.at(category);
    if (category == commands) { return scratch.group(category, selector.current_); }
    if (trees_.at(category) == 1) { return scratch.group(category, 0); }
    auto const width = category == literals ? literal_contexts : distance_contexts;
    auto const value = context_values(scratch, category).subspan((selector.current_ * width) + context).front();
    return scratch.group(category, std::to_integer<unsigned>(value));
  }

  auto advance(input &source, tables scratch) noexcept -> bool
  {
    unsigned value{};
    constexpr unsigned parameter_bits = 6;
    switch (next_) {
    case stage::types:
      types(source, scratch);
      break;
    case stage::type_tree:
      if (prefix_.advance(source, scratch.slot(2 * category_))) {
        prefix_.reset(count_codes);
        next_ = stage::count_tree;
      }
      break;
    case stage::count_tree:
      if (prefix_.advance(source, scratch.slot((2 * category_) + 1))) { next_ = stage::first; }
      break;
    case stage::first:
      if (selectors_.at(category_).select(source, scratch, category_)) { next_category(); }
      break;
    case stage::parameters:
      if (source.read(parameter_bits, value, field::match_distance)) {
        parameters_.postfix_ = value & 3U;
        parameters_.direct_ = (value >> 2U) << parameters_.postfix_;
        next_ = stage::mode;
      }
      break;
    case stage::mode:
      if (source.read(2, modes_.at(index_), field::selector)) {
        if (++index_ == selectors_.at(literals).types_) {
          category_ = literals;
          next_ = stage::trees;
        }
      }
      break;
    case stage::trees:
      trees(source, scratch);
      break;
    case stage::map:
      contexts(source, scratch);
      break;
    case stage::group:
      group(source, scratch);
      break;
    case stage::done:
      break;
    }
    return next_ == stage::done;
  }
};
}// namespace dacoexec::detail::brotli
#endif
