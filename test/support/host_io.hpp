#ifndef DACOEXEC_TEST_HOST_IO_HPP
#define DACOEXEC_TEST_HOST_IO_HPP

#include <algorithm>
#include <cstddef>
#include <dacoexec/encoder.hpp>
#include <exception>
#include <span>

namespace dacoexec::test {
// A scripted read failure happens immediately after the supplied prefix.
struct page_source
{
  std::span<std::byte const> remaining_;
  bool fail_ = false;
  std::size_t calls_ = 0;

  auto read(std::span<std::byte> destination) -> std::size_t
  {
    ++calls_;
    if (remaining_.empty() && fail_) { throw read_failure{}; }
    auto const count = std::min(destination.size(), remaining_.size());
    std::ranges::copy(remaining_.first(count), destination.begin());
    remaining_ = remaining_.subspan(count);
    return count;
  }

  auto operator()(std::span<std::byte> destination) -> read_result
  {
    if (remaining_.empty() && fail_) {
      ++calls_;
      return { .failed_ = true };
    }
    return { .count_ = read(destination), .final_ = remaining_.empty() && !fail_ };
  }

  struct read_failure : std::exception
  {
  };
};

struct bounded_sink
{
  std::span<std::byte> storage_;
  std::size_t accepted_ = 0;
  std::size_t calls_ = 0;

  struct short_write : std::exception
  {
  };

  auto operator()(std::span<std::byte const> input) -> write_result
  {
    ++calls_;
    auto space = storage_.subspan(accepted_);
    auto const count = std::min(input.size(), space.size());
    std::ranges::copy(input.first(count), space.begin());
    accepted_ += count;
    return { .accepted_ = count };
  }

  void write(std::span<std::byte const> input)
  {
    if ((*this)(input).accepted_ != input.size()) { throw short_write{}; }
  }
};
}// namespace dacoexec::test
#endif
