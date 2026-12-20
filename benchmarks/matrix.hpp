#ifndef DACOEXEC_BENCHMARK_MATRIX_HPP
#define DACOEXEC_BENCHMARK_MATRIX_HPP

#include "peak_allocations.hpp"
#include <algorithm>
#include <atomic>
#include <benchmark/benchmark.h>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <span>
#include <stdexcept>
#include <vector>

namespace matrix {
using bytes = std::vector<std::byte>;
using view = std::span<std::byte const>;

void dump(std::filesystem::path const &path, view data);
void dump_typed(std::filesystem::path const &directory);
void register_typed();

// Timed operations release their scratch storage and copy results into
// caller buffers reserved before the probe. Registration fixes iterations at one.
inline void measure(benchmark::State &state, auto operation)
{
  std::size_t peak = 0;
  for ([[maybe_unused]] auto iteration : state) {
    dacoexec::test::peak_allocations const allocations;
    std::atomic_signal_fence(std::memory_order_seq_cst);
    operation();
    std::atomic_signal_fence(std::memory_order_seq_cst);
    peak = std::max(peak, allocations.bytes());
    if (!allocations.released()) { throw std::logic_error("Unexpected retained heap storage"); }
  }
  state.counters["peak_bytes"] = static_cast<double>(peak);
}

inline void run(benchmark::State &state, bool inverse, std::size_t size, auto forward, auto backward)
{
  if (inverse) {
    forward();
    measure(state, backward);
  } else {
    measure(state, forward);
    backward();
  }
  state.SetBytesProcessed(state.iterations() * static_cast<std::int64_t>(size));
  state.counters["input_bytes"] = static_cast<double>(size);
}

inline void sizes(benchmark::State &state, std::size_t encoded, std::size_t plain)
{
  state.counters["encoded_bytes"] = static_cast<double>(encoded);
  state.counters["ratio"] = static_cast<double>(encoded) / static_cast<double>(plain);
}

}// namespace matrix
#endif
