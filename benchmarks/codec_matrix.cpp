// One complete 1 MiB stream per sample. Verification and fixture construction
// happen outside the measured loop. Use a single thread for the heap probe.
#include "codec_cases.hpp"
#include "peak_allocations.hpp"
#include <algorithm>
#include <array>
#include <benchmark/benchmark.h>
#include <cstddef>
#include <cstdint>
#include <dacoexec/bwt.hpp>
#include <dacoexec/detail/support/endian.hpp>
#include <dacoexec/mtf.hpp>
#include <exception>
#include <filesystem>
#include <fstream>
#include <ios>
#include <iostream>
#include <iterator>
#include <random>
#include <span>
#include <stdexcept>
#include <string>
#include <string_view>
#include <type_traits>
#include <vector>

namespace {
using bytes = std::vector<std::byte>;
using view = std::span<std::byte const>;
constexpr std::size_t input_size = 1U << 20U;
constexpr std::size_t block_size = 32U << 10U;
constexpr auto block_count = input_size / block_size;
constexpr std::array datasets{ "constant", "periodic", "skewed", "uniform", "text" };

auto fixture(std::string_view name) -> bytes
{
  bytes result(input_size);
  if (name == "constant") { return result; }
  if (name == "skewed" || name == "uniform") {
    constexpr unsigned seed = 1729;
    constexpr unsigned skew = 16;
    std::mt19937 engine(seed);
    for (auto &value : result) {
      if (name == "uniform" || engine() % skew == 0) { value = static_cast<std::byte>(engine()); }
    }
    return result;
  }
  std::string pattern = "abracadabra";
  if (name == "text") {
    std::ifstream file(DACOEXEC_MATRIX_TEXT, std::ios::binary);
    pattern.assign(std::istreambuf_iterator<char>(file), std::istreambuf_iterator<char>());
    if (pattern.empty() || file.bad()) { throw std::runtime_error("Missing or unreadable README_design.md"); }
  }
  for (std::size_t i = 0; i < result.size(); ++i) {
    result.at(i) = static_cast<std::byte>(pattern.at(i % pattern.size()));
  }
  return result;
}

// Preallocate caller-owned sinks so live allocations measure codec workspaces.
struct sink
{
  bytes data_;

  sink()
  {
    constexpr std::size_t overhead = 21 + (block_count * 13);
    data_.reserve(input_size + overhead);
  }

  void write(view chunk) { data_.insert(data_.end(), chunk.begin(), chunk.end()); }
};

// Inspect frame tags, skipping metadata excluded from P by legacy formats.
auto raw_rate(view wire, std::string_view magic) -> double
{
  constexpr std::size_t archive_header = 8;
  constexpr std::size_t frame_header = 13;
  constexpr std::size_t payload_offset = 5;
  constexpr std::size_t huffman_lengths = 256;
  constexpr std::byte end{ 0xff };
  if (wire.size() < archive_header) { throw std::logic_error("Short archive"); }
  wire = wire.subspan(archive_header);
  std::size_t raw = 0;
  for (std::size_t frame = 0; frame < block_count; ++frame) {
    if (wire.size() < frame_header || wire.front() == end) { throw std::logic_error("Missing frame"); }
    auto const tag = wire.front();
    auto const payload = dacoexec::detail::support::read_u32_le(wire.subspan<payload_offset, 4>());
    wire = wire.subspan(frame_header);
    std::size_t metadata = 0;
    if (tag == std::byte{}) {
      ++raw;
    } else if (magic == "DHF1") {
      metadata = huffman_lengths;
    } else if (magic == "DAC1" && tag == std::byte{ 3 }) {
      metadata = 4;
    } else if (magic == "DAN1" || (magic == "DAC1" && tag == std::byte{ 1 })) {
      if (wire.size() < 3) { throw std::logic_error("Short model"); }
      metadata = 3U + (3U * dacoexec::detail::support::read_u16_le(wire.subspan<1, 2>()));
    }
    if (metadata > wire.size() || payload > wire.size() - metadata) { throw std::logic_error("Short body"); }
    wire = wire.subspan(metadata + payload);
  }
  if (wire.size() != frame_header || wire.front() != end) { throw std::logic_error("Missing END"); }
  return static_cast<double>(raw) / block_count;
}

void measure(benchmark::State &state, auto operation)
{
  std::size_t peak = 0;
  for ([[maybe_unused]] auto iteration : state) {
    dacoexec::test::peak_allocations const allocations;
    operation();
    peak = std::max(peak, allocations.bytes());
    if (!allocations.released()) { throw std::logic_error("Unexpected retained heap storage"); }
  }
  state.SetBytesProcessed(state.iterations() * static_cast<std::int64_t>(input_size));
  state.counters["peak_bytes"] = static_cast<double>(peak);
}

void codec(benchmark::State &state,
  view plain,
  auto encode,
  auto decode,
  auto options,
  std::string_view magic,
  bool inverse)
{
  sink compressed;
  sink restored;
  if constexpr (requires { options.block_size_; }) {
    if constexpr (!std::is_same_v<decltype(options), dacoexec::lz4::stream_options>) {
      options.block_size_ = block_size;
    }
  }
  auto const forward = [&]() -> void {
    compressed.data_.clear();
    auto stats = encode(plain, compressed, options);
    benchmark::DoNotOptimize(stats.output_bytes_);
  };
  auto const backward = [&]() -> void {
    restored.data_.clear();
    view const wire(compressed.data_);
    auto stats = decode(wire, restored, {});
    benchmark::DoNotOptimize(stats.output_bytes_);
  };
  if (inverse) {
    forward();
    measure(state, backward);
  } else {
    measure(state, forward);
    backward();
  }
  if (!std::ranges::equal(restored.data_, plain)) { throw std::logic_error("Stream round trip failed"); }
  state.counters["ratio"] = static_cast<double>(compressed.data_.size()) / input_size;
  if (!magic.empty()) { state.counters["raw_rate"] = raw_rate(compressed.data_, magic); }
}

void transform(benchmark::State &state, view plain, bool bwt, bool inverse)
{
  std::array<std::uint32_t, block_count> rows{};
  sink encoded;
  sink restored;
  auto const forward = [&]() -> void {
    encoded.data_.clear();
    for (std::size_t i = 0; i < rows.size(); ++i) {
      auto const block = plain.subspan(i * block_size, block_size);
      if (bwt) {
        auto const result = dacoexec::bwt::transform(block);
        rows.at(i) = result.primary_index_;
        encoded.write(result.last_column_);
      } else {
        encoded.write(dacoexec::mtf::encode(block));
      }
    }
  };
  auto const backward = [&]() -> void {
    restored.data_.clear();
    for (std::size_t i = 0; i < rows.size(); ++i) {
      auto const block = view(encoded.data_).subspan(i * block_size, block_size);
      restored.write(bwt ? dacoexec::bwt::inverse(block, rows.at(i)) : dacoexec::mtf::decode(block));
    }
  };
  if (inverse) {
    forward();
    measure(state, backward);
  } else {
    measure(state, forward);
    backward();
  }
  if (!std::ranges::equal(restored.data_, plain)) { throw std::logic_error("Transform round trip failed"); }
}

void register_matrix()
{
  for (auto const *dataset : datasets) {
    for (bool inverse : { false, true }) {
      auto const suffix = std::string("/") + dataset + (inverse ? "/decode" : "/encode");
      dacoexec::test::for_each_codec<view, sink, view const, sink>(
        [=](char const *name, std::string_view magic, auto encode, auto decode, auto options) -> void {
          auto const label = std::string(magic.empty() ? "raw/" : "archive/") + name + suffix;
          benchmark::RegisterBenchmark(label,
            [=](benchmark::State &state) -> void {
              auto const input = fixture(dataset);
              codec(state, input, encode, decode, options, magic, inverse);
            })
            ->Iterations(1)
            ->UseRealTime();
        });
      for (bool const bwt : { false, true }) {
        auto const label = (bwt ? "transform/bwt" : "transform/mtf") + suffix;
        benchmark::RegisterBenchmark(label,
          [=](benchmark::State &state) -> void {
            auto const input = fixture(dataset);
            transform(state, input, bwt, inverse);
          })
          ->Iterations(1)
          ->UseRealTime();
      }
    }
  }
}
}// namespace

auto main(int argc, char **argv) -> int
try {
  auto const args = std::span(argv, static_cast<std::size_t>(argc));
  if (args.size() == 3 && std::string_view(args.subspan(1).front()) == "--dump-inputs") {
    std::filesystem::path const directory(args.back());
    std::filesystem::create_directories(directory);
    for (auto const *dataset : datasets) {
      std::ofstream file(directory / dataset, std::ios::binary);
      for (auto value : fixture(dataset)) { file.put(static_cast<char>(value)); }
      file.close();
      if (!file) { throw std::runtime_error("Cannot write benchmark fixture"); }
    }
    return 0;
  }
  benchmark::Initialize(&argc, argv);
  if (benchmark::ReportUnrecognizedArguments(argc, argv)) { return 1; }
  register_matrix();
  benchmark::RunSpecifiedBenchmarks();
  benchmark::Shutdown();
  return 0;
} catch (std::exception const &error) {
  std::cerr << error.what() << '\n';
  return 1;
}
