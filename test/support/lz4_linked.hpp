//! Test the linked parser separately from frame assembly with a reference dictionary.
#ifndef DACOEXEC_TEST_LZ4_LINKED_HPP
#define DACOEXEC_TEST_LZ4_LINKED_HPP
#include <algorithm>
#include <cstddef>
#include <dacoexec/detail/codec/step_decoder.hpp>
#include <dacoexec/detail/lz/raw_block.hpp>
#include <dacoexec/detail/lz4/format.hpp>
#include <dacoexec/detail/lz4/input_block.hpp>
#include <dacoexec/result.hpp>
#include <span>

namespace dacoexec::test {
struct linked_limits
{
  std::size_t max_input_bytes_ = 2 * detail::lz::default_block_size;
  std::size_t max_output_bytes_ = detail::lz::default_block_size;
  std::span<std::byte const> history_{};

  [[nodiscard]] auto capacity() const noexcept -> std::size_t { return max_output_bytes_; }
};

struct linked_block : detail::lz::raw_block<detail::lz4::input_block, linked_limits>
{
  auto start(linked_limits options, std::span<std::byte> workspace) noexcept -> result<void>
  {
    plain_.history_.bytes_ = options.history_.last(std::min(options.history_.size(), detail::lz4::window));
    return raw_block::start(options, workspace);
  }
};

using linked_decoder = detail::codec::step_decoder<linked_block>;
}// namespace dacoexec::test
#endif
