#include <dacoexec/decoder.hpp>
#include <dacoexec/encoder.hpp>
#include <limits>
// Standalone DHF1 release comparison. See docs/dhf1.md.
#include "../test/support/host_io.hpp"
#include "../test/support/peak_allocations.hpp"
#include <algorithm>
#include <array>
#include <chrono>
#include <cstddef>
#include <cstdlib>
#include <dacoexec/errc.hpp>
#include <dacoexec/huffman.hpp>
#include <dacoexec/huffman_decoder.hpp>
#include <iostream>
#include <vector>

namespace {
using bytes = std::vector<std::byte>;
using dacoexec::test::bounded_sink;
namespace dhf = dacoexec::huffman;

void measure(char const *name, auto operation)
{
  constexpr unsigned iterations = 5;
  constexpr std::size_t batches = 5;
  std::array<double, batches> times{};
  std::size_t attempts = 0;
  std::size_t peak = 0;
  for (auto &sample : times) {
    dacoexec::test::peak_allocations const counter;
    auto const start = std::chrono::steady_clock::now();
    for (unsigned index = 0; index < iterations; ++index) { operation(); }
    sample = std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count();
    if (!counter.released()) { std::abort(); }
    attempts = counter.attempts() / iterations;
    peak = counter.bytes();
  }
  std::ranges::sort(times);
  std::cout << name << ' ' << iterations / times.at(batches / 2) << " MiB/s " << attempts << " allocations " << peak
            << " peak\n";
}

void compare(bytes &plain)
{
  constexpr std::size_t overhead = 34;
  bytes wire(plain.size() + overhead);
  std::size_t size = 0;
  measure("encode", [&]() -> void {
    bounded_sink sink{ .storage_ = wire };
    dacoexec::test::page_source source{ .remaining_ = plain };
    auto const status = dhf::encode(source, sink);
    if (!status.value_if() || status.value_if()->status_ != dacoexec::encode_status::complete) { std::abort(); }
    auto const stats = *status.value_if();
    size = sink.accepted_;
    if (size != stats.output_bytes_ || stats.input_bytes_ != plain.size()) { std::abort(); }
  });
  wire.resize(size);
  std::cout << "bytes " << size << '\n';
  bytes output(plain.size());
  bytes scratch(plain.size());
  for (bool damaged : { false, true }) {
    if (damaged) { wire.pop_back(); }
    measure(damaged ? "truncated" : "decode", [&]() -> void {
      dhf::decoder decoder;
      if (!decoder.reset({ .max_frame_size_ = plain.size(), .max_output_bytes_ = plain.size() }, scratch).has_value()) {
        std::abort();
      }
      auto const status = decoder.step(wire, true, output, std::numeric_limits<dacoexec::work_quota>::max());
      if (damaged) {
        if (!status.error_if() || status.error_if()->code_ != dacoexec::errc::truncated_archive) { std::abort(); }
      } else if (!status.has_value() || !decoder.progress().complete_) {
        std::abort();
      }
      if (decoder.progress().written_ != plain.size()) { std::abort(); }
    });
    if (output != plain) { std::abort(); }
  }
}
}// namespace

auto main() -> int
try {
  constexpr auto mebibyte = 1U << 20U;
  constexpr unsigned symbols = 251;
  constexpr unsigned run = 32;
  bytes plain(mebibyte);
  for (std::size_t index = 0; index < plain.size(); ++index) {
    plain.at(index) = static_cast<std::byte>((index / run) % symbols);
  }
  compare(plain);
  std::ranges::fill(plain, std::byte{ 1 });
  compare(plain);
  for (std::size_t index = 0; index < plain.size(); ++index) { plain.at(index) = static_cast<std::byte>(index); }
  compare(plain);
} catch (...) {
  return 1;
}
