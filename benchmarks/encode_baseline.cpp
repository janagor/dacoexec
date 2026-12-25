// Standalone release measurement. See docs/encoding.md.
#include "../test/support/encode_cases.hpp"
#include "../test/support/peak_allocations.hpp"
#include <algorithm>
#include <array>
#include <chrono>
#include <cstddef>
#include <cstdlib>
#include <dacoexec/deflate.hpp>
#include <dacoexec/gzip.hpp>
#include <dacoexec/rle.hpp>
#include <dacoexec/zlib.hpp>
#include <iostream>
#include <span>
#include <vector>

namespace {
struct counting_sink
{
  std::size_t written_ = 0;

  void write(std::span<std::byte const> bytes) { written_ += bytes.size(); }
};

void measure(char const *name, std::vector<std::byte> &plain, auto options)
{
  constexpr std::size_t iterations = 5;
  constexpr std::size_t batches = 5;
  std::array<double, batches> seconds{};
  std::size_t size = 0;
  std::size_t attempts = 0;
  std::size_t peak = 0;
  for (auto &sample : seconds) {
    dacoexec::test::peak_allocations const counter;
    auto const start = std::chrono::steady_clock::now();
    for (std::size_t i = 0; i < iterations; ++i) {
      counting_sink sink;
      auto const stats = dacoexec::test::encode_checked(plain, sink, options);
      if (stats.input_bytes_ != plain.size() || stats.output_bytes_ != sink.written_) { std::abort(); }
      size = sink.written_;
    }
    sample = std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count();
    if (!counter.released()) { std::abort(); }
    attempts = counter.attempts() / iterations;
    peak = counter.bytes();
  }
  std::ranges::sort(seconds);
  std::cout << name << ' ' << iterations / seconds.at(batches / 2) << " MiB/s " << size << " bytes " << attempts
            << " allocations " << peak << " peak\n";
}
}// namespace

auto main() -> int
try {
  constexpr std::size_t mebibyte = 1U << 20U;
  constexpr std::size_t run = 32;
  constexpr std::size_t alphabet = 251;
  std::vector<std::byte> plain(mebibyte);
  for (std::size_t i = 0; i < plain.size(); ++i) { plain.at(i) = static_cast<std::byte>((i / run) % alphabet); }
  measure("rle", plain, dacoexec::rle::encode_options{});
  measure("deflate", plain, dacoexec::deflate::encode_options{});
  measure("zlib", plain, dacoexec::zlib::encode_options{});
  measure("gzip", plain, dacoexec::gzip::encode_options{});
  return 0;
} catch (...) {
  return 1;
}
