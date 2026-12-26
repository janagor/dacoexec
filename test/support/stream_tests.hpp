//! Catch2 drivers for incremental codecs with caller-owned workspace.
#ifndef DACOEXEC_TEST_STREAM_TESTS_HPP
#define DACOEXEC_TEST_STREAM_TESTS_HPP
#include "archive_schedules.hpp"
#include <algorithm>
#include <array>
#include <catch2/catch_test_macros.hpp>
#include <cstddef>
#include <dacoexec/decoder.hpp>
#include <dacoexec/encoder.hpp>
#include <dacoexec/result.hpp>
#include <optional>
#include <span>
#include <vector>

namespace dacoexec::test::stream {
using bytes = std::span<std::byte const>;
using buffer = std::vector<std::byte>;

// NOLINTBEGIN(cppcoreguidelines-avoid-magic-numbers,readability-magic-numbers) Fragmented output schedule.
struct observation
{
  buffer data_;
  dacoexec::decode_progress progress_{};
  std::optional<dacoexec::failure> failure_;
  auto operator==(observation const &) const -> bool = default;
};

template<class Decoder>
auto observe(bytes input, typename Decoder::limits_type limits, std::size_t split = 0) -> observation
{
  observation seen;
  Decoder stream;
  auto const scratch = test::replay_storage(stream.workspace_size(limits));
  REQUIRE(stream.reset(limits, scratch).has_value());
  std::array<std::byte, 13> output{};
  auto pending = input.first(split);
  bool final = split == input.size();
  for (std::size_t calls = 0; calls < 100000; ++calls) {
    auto const step =
      stream.step(pending, final, calls % 3 == 0 ? std::span<std::byte>{} : std::span<std::byte>(output), 1);
    auto progress = stream.progress();
    pending = pending.subspan(progress.consumed_);
    auto const part = bytes(output).first(progress.written_);
    seen.data_.insert(seen.data_.end(), part.begin(), part.end());
    if (auto const *error = step.error_if()) {
      seen.failure_ = *error;
    } else if (*step.value_if() == step_status::need_input) {
      REQUIRE(pending.empty());
      REQUIRE_FALSE(final);
      pending = input.subspan(split);
      final = true;
    }
    if (seen.failure_ || progress.complete_) {
      progress.consumed_ = 0;
      progress.written_ = 0;
      seen.progress_ = progress;
      return seen;
    }
  }
  FAIL("Incremental decoder failed to terminate");
}

struct source
{
  bytes input_;
  std::size_t page_ = 1;
  bool separate_ = false;

  auto operator()(std::span<std::byte> destination) -> dacoexec::read_result
  {
    auto const size = std::min({ input_.size(), page_, destination.size() });
    std::ranges::copy(input_.first(size), destination.begin());
    input_ = input_.subspan(size);
    return { .count_ = size, .final_ = separate_ ? size == 0 : input_.empty() };
  }
};

struct sink
{
  buffer output_;
  std::size_t calls_{};
  std::size_t fail_{};

  auto operator()(bytes part) -> dacoexec::write_result
  {
    auto const accepted = part.first(part.size() - static_cast<unsigned>(++calls_ == fail_));
    output_.insert(output_.end(), accepted.begin(), accepted.end());
    return { .accepted_ = accepted.size() };
  }
};

// NOLINTEND(cppcoreguidelines-avoid-magic-numbers,readability-magic-numbers)
}// namespace dacoexec::test::stream
#endif
