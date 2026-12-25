//! Pull-based raw DEFLATE over a stable, single-pass source.
#ifndef DACOEXEC_VIEWS_DEFLATE_HPP
#define DACOEXEC_VIEWS_DEFLATE_HPP

#include <cstddef>
#include <cstdint>
#include <dacoexec/detail/concepts.hpp>
#include <dacoexec/detail/deflate/encode.hpp>
#include <dacoexec/detail/io/output_sink.hpp>
#include <dacoexec/detail/views/chunk_view.hpp>
#include <iterator>
#include <optional>
#include <ranges>
#include <span>
#include <utility>
#include <vector>

namespace dacoexec::detail::views {
template<byte_input_range V> class deflate_encoder
{
  using sink = io::iterator_sink<std::back_insert_iterator<std::vector<std::byte>>>;
  using stream = deflate::encoder<V, sink, deflate::block_encoder>;

public:
  deflate_encoder(V source, std::size_t size) : source_(std::move(source)), size_(size) {}

  [[nodiscard]] auto next() -> std::span<std::byte const>
  {
    // Bind the writer only after the producer has reached its stable address.
    if (!stream_) {
      sink_.emplace(std::back_inserter(bytes_));
      stream_.emplace(source_, *sink_, size_, deflate::block_encoder{});
    }
    bytes_.clear();
    if (!stream_->next()) { return {}; }
    return bytes_;
  }

private:
  V source_;
  std::size_t size_;
  std::vector<std::byte> bytes_;
  std::optional<sink> sink_;
  std::optional<stream> stream_;
};

template<template<class> class Producer, class Option> struct deflate_closure
{
  Option option_;

  template<std::ranges::viewable_range R>
    requires byte_input_range<std::views::all_t<R>>
  [[nodiscard]] auto operator()(R &&source) const
  {
    using producer = Producer<std::views::all_t<R>>;
    return chunk_view<producer>{ producer{ std::views::all(std::forward<R>(source)), option_ } };
  }

  template<std::ranges::viewable_range R>
    requires byte_input_range<std::views::all_t<R>>
  [[nodiscard]] friend auto operator|(R &&source, deflate_closure const &adaptor)
  { return adaptor(std::forward<R>(source)); }
};
}// namespace dacoexec::detail::views
#endif// DACOEXEC_VIEWS_DEFLATE_HPP
