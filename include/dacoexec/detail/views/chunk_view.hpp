//! Shared single-pass cursor over bounded producer chunks.
#ifndef DACOEXEC_VIEWS_CHUNK_VIEW_HPP
#define DACOEXEC_VIEWS_CHUNK_VIEW_HPP
#include <cstddef>
#include <iterator>
#include <memory>
#include <ranges>
#include <type_traits>
#include <utility>

namespace dacoexec::detail::views {
// Producer::next() returns storage valid until its next call. An empty chunk is EOF.
template<class Producer> class chunk_view : public std::ranges::view_interface<chunk_view<Producer>>
{
  using chunk_type = decltype(std::declval<Producer &>().next());

  struct state
  {
    explicit state(Producer producer) : producer_(std::move(producer)) {}

    auto load() -> void
    {
      try {
        chunk_ = producer_.next();
        index_ = 0;
        finished_ = chunk_.empty();
      } catch (...) {
        chunk_ = {};
        finished_ = true;
        throw;
      }
    }

    auto advance() -> void
    {
      ensure_current();
      ++index_;
    }

    // The initial empty chunk and an increment past a chunk's final element both
    // leave producer work pending. Only an operation that needs the current
    // position loads it; begin() and counted consumers taking zero do no work.
    auto ensure_current() -> void
    {
      if (!finished_ && index_ == chunk_.size()) { load(); }
    }

    Producer producer_;
    chunk_type chunk_;
    std::size_t index_ = 0;
    bool finished_ = false;
  };

public:
  chunk_view() = default;

  explicit chunk_view(Producer producer) : state_(std::make_unique<state>(std::move(producer))) {}

  chunk_view(chunk_view const &) = delete;
  auto operator=(chunk_view const &) -> chunk_view & = delete;
  chunk_view(chunk_view &&) noexcept = default;
  auto operator=(chunk_view &&) noexcept -> chunk_view & = default;
  ~chunk_view() = default;

  class iterator
  {
  public:
    using iterator_concept = std::input_iterator_tag;
    using iterator_category = std::input_iterator_tag;
    using value_type = typename chunk_type::value_type;
    using difference_type = std::ptrdiff_t;
    // Preserve the by-value byte API and let consumers move whole blocks out.
    using reference = std::conditional_t<std::is_same_v<value_type, std::byte>, std::byte, value_type &>;
    using pointer = void;

    iterator() = default;

    [[nodiscard]] auto operator*() const -> reference
    {
      state_->ensure_current();
      return state_->chunk_.subspan(state_->index_).front();
    }

    auto operator++() -> iterator &
    {
      state_->advance();
      return *this;
    }

    auto operator++(int) -> void { ++*this; }

    [[nodiscard]] friend auto operator==(iterator const &cursor, [[maybe_unused]] std::default_sentinel_t sentinel)
      -> bool
    {
      if (cursor.state_ == nullptr) { return true; }
      cursor.state_->ensure_current();
      return cursor.state_->finished_;
    }

  private:
    friend class chunk_view;

    explicit iterator(state *position) : state_(position) {}

    state *state_ = nullptr;
  };

  [[nodiscard]] auto begin() noexcept -> iterator { return iterator{ state_.get() }; }

  [[nodiscard]] auto end() const noexcept -> std::default_sentinel_t { return {}; }

private:
  std::unique_ptr<state> state_;
};
}// namespace dacoexec::detail::views
#endif
