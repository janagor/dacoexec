#include "../test/support/encode_cases.hpp"
#include "../test/support/lz_cases.hpp"
// One complete 1 MiB stream per sample. Verification and fixture construction
// happen outside the measured loop. Use a single thread for the heap probe.
#include "codec_cases.hpp"
#include "matrix.hpp"
#include <algorithm>
#include <array>
#include <benchmark/benchmark.h>
#include <cstddef>
#include <cstdint>
#include <dacoexec/bwt.hpp>
#include <dacoexec/detail/support/endian.hpp>
#include <dacoexec/lz4.hpp>
#include <dacoexec/lzf.hpp>
#include <dacoexec/mtf.hpp>
#include <dacoexec/snappy.hpp>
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

void matrix::dump(std::filesystem::path const &path, view data)
{
  std::ofstream file(path, std::ios::binary);
  for (auto value : data) { file.put(static_cast<char>(value)); }
  file.close();
  if (!file) { throw std::runtime_error("Cannot write benchmark fixture"); }
}

namespace {
using matrix::bytes;
using matrix::view;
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

  sink() { data_.reserve(input_size * 2); }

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

// The LZ4 writer emits a seven-byte header, independent blocks and
// an eight-byte trailer. Snappy starts with a ten-byte identifier.
auto stored_rate(view wire, bool lz4) -> double
{
  constexpr std::size_t frame_header = 7;
  constexpr std::size_t identifier = 10;
  constexpr std::size_t trailer = 8;
  constexpr std::uint32_t stored_flag = 1U << 31U;
  auto const chunks = lz4 ? input_size / dacoexec::lz4::encode_options{}.block_size_ : block_count;
  wire = wire.subspan(lz4 ? frame_header : identifier);
  std::size_t stored = 0;
  for (std::size_t index = 0; index < chunks; ++index) {
    if (wire.size() < 4) { throw std::logic_error("Missing chunk"); }
    auto const field = dacoexec::detail::support::read_u32_le(wire.first<4>());
    auto const length = lz4 ? field & ~stored_flag : field >> 8U;
    if (lz4 ? (field & stored_flag) != 0 : wire.front() == std::byte{ 1 }) { ++stored; }
    wire = wire.subspan(4);
    if (wire.size() < length) { throw std::logic_error("Short chunk"); }
    wire = wire.subspan(length);
  }
  if (wire.size() != (lz4 ? trailer : 0U)) { throw std::logic_error("Unexpected trailer"); }
  return static_cast<double>(stored) / static_cast<double>(chunks);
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
    if constexpr (!std::is_same_v<decltype(options), dacoexec::lz4::encode_options>) {
      options.block_size_ = block_size;
    }
    state.counters["block_bytes"] = static_cast<double>(options.block_size_);
  } else {
    constexpr std::size_t level_unit = 100000;
    state.counters["block_bytes"] = static_cast<double>(options.level_ * level_unit);
  }
  auto const forward = [&]() -> void {
    compressed.data_.clear();
    auto stats = encode(plain, compressed, options);
    benchmark::DoNotOptimize(stats.output_bytes_);
  };
  auto const backward = [&]() -> void {
    restored.data_.clear();
    view const wire(compressed.data_);
    auto stats = [&] {
      if constexpr (std::is_same_v<decltype(options), dacoexec::rle::encode_options>) {
        return dacoexec::test::checked_stats(decode(wire, restored, { options.block_size_, plain.size() }));
      } else {
        return dacoexec::test::checked_stats(decode(wire, restored, {}));
      }
    }();
    benchmark::DoNotOptimize(stats.output_bytes_);
  };
  matrix::run(state, inverse, plain.size(), forward, backward);
  if (!std::ranges::equal(restored.data_, plain)) { throw std::logic_error("Stream round trip failed"); }
  matrix::sizes(state, compressed.data_.size(), input_size);
  if constexpr (std::is_same_v<decltype(options), dacoexec::lz4::encode_options>) {
    state.counters["raw_rate"] = stored_rate(compressed.data_, true);
  }
  if constexpr (std::is_same_v<decltype(options), dacoexec::snappy::encode_options>) {
    state.counters["raw_rate"] = stored_rate(compressed.data_, false);
  }
  if (!magic.empty()) { state.counters["raw_rate"] = raw_rate(compressed.data_, magic); }
}

void raw_block(benchmark::State &state, view plain, auto encode, auto decode, bool inverse)
{
  std::array<std::size_t, block_count> lengths{};
  sink encoded;
  sink restored;
  auto const forward = [&]() -> void {
    encoded.data_.clear();
    for (std::size_t i = 0; i < lengths.size(); ++i) {
      auto const result = encode(plain.subspan(i * block_size, block_size));
      lengths.at(i) = result.size();
      encoded.write(result);
    }
  };
  auto const backward = [&]() -> void {
    restored.data_.clear();
    view remaining(encoded.data_);
    for (auto length : lengths) {
      auto const block = decode(remaining.first(length));
      if (block.size() != block_size) { throw std::logic_error("Raw block size mismatch"); }
      restored.write(block);
      remaining = remaining.subspan(length);
    }
  };
  matrix::run(state, inverse, plain.size(), forward, backward);
  if (!std::ranges::equal(restored.data_, plain)) { throw std::logic_error("Raw block round trip failed"); }
  state.counters["block_bytes"] = block_size;
  matrix::sizes(state, encoded.data_.size(), input_size);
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
        std::vector<std::byte> column(block.size());
        auto const row = dacoexec::bwt::transform(block, column);
        if (!row.has_value()) { throw std::logic_error("Invalid BWT forward size"); }
        rows.at(i) = *row.value_if();
        encoded.write(column);
      } else {
        std::vector<std::byte> output(block.size());
        if (!dacoexec::mtf::encode(block, output).has_value()) { throw std::logic_error("Invalid symbol count"); }
        encoded.write(output);
      }
    }
  };
  auto const backward = [&]() -> void {
    restored.data_.clear();
    for (std::size_t i = 0; i < rows.size(); ++i) {
      auto const block = view(encoded.data_).subspan(i * block_size, block_size);
      if (bwt) {
        std::vector<std::byte> output(block.size());
        std::vector<std::byte> scratch(dacoexec::bwt::workspace_size(block.size()));
        if (!dacoexec::bwt::inverse(block, rows.at(i), output, scratch).has_value()) {
          throw std::logic_error("Invalid BWT block");
        }
        restored.write(output);
      } else {
        std::vector<std::byte> output(block.size());
        if (!dacoexec::mtf::decode(block, output).has_value()) { throw std::logic_error("Invalid rank count"); }
        restored.write(output);
      }
    }
  };
  matrix::run(state, inverse, plain.size(), forward, backward);
  state.counters["block_bytes"] = block_size;
  if (!std::ranges::equal(restored.data_, plain)) { throw std::logic_error("Transform round trip failed"); }
}

void register_matrix()
{
  for (auto const *dataset : datasets) {
    for (bool inverse : { false, true }) {
      auto const suffix = std::string("/") + dataset + (inverse ? "/decode" : "/encode");
      dacoexec::test::for_each_codec<view, sink, view const, sink>(
        [=](char const *name, std::string_view magic, auto encode, auto decode, auto options) -> void {
          auto const *const group = std::string_view(name) == "deflate" ? "raw/" : "stream/";
          auto const label = std::string(magic.empty() ? group : "archive/") + name + suffix;
          benchmark::RegisterBenchmark(label,
            [=](benchmark::State &state) -> void {
              auto const input = fixture(dataset);
              codec(state, input, encode, decode, options, magic, inverse);
            })
            ->Iterations(1)
            ->UseRealTime();
        });
      auto const add = [=](std::string const &name, auto encode, auto decode) -> void {
        benchmark::RegisterBenchmark(std::string("block/").append(name).append(suffix),
          [=](benchmark::State &state) -> void { raw_block(state, fixture(dataset), encode, decode, inverse); })
          ->Iterations(1)
          ->UseRealTime();
      };
      add(
        "lzf",
        [](view data) -> bytes { return dacoexec::test::encode_bytes<dacoexec::lzf::encode_options>(data); },
        [](view data) -> bytes {
          return dacoexec::test::valid_lz<dacoexec::lzf::decoder>(data, { .expected_size_ = block_size });
        });
      add(
        "lz4",
        [](view data) -> bytes { return dacoexec::test::encode_bytes<dacoexec::lz4::block_encode_options>(data); },
        [](view data) -> bytes {
          return dacoexec::test::valid_lz<dacoexec::lz4::block_decoder>(data, { .max_output_bytes_ = block_size });
        });
      add(
        "snappy",
        [](view data) -> bytes { return dacoexec::test::encode_bytes<dacoexec::snappy::block_encode_options>(data); },
        [](view data) -> bytes {
          return dacoexec::test::valid_lz<dacoexec::snappy::block_decoder>(data, { .max_output_bytes_ = block_size });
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
    for (auto const *dataset : datasets) { matrix::dump(directory / dataset, fixture(dataset)); }
    matrix::dump_typed(directory);
    return 0;
  }
  benchmark::Initialize(&argc, argv);
  if (benchmark::ReportUnrecognizedArguments(argc, argv)) { return 1; }
  register_matrix();
  matrix::register_typed();
  benchmark::RunSpecifiedBenchmarks();
  benchmark::Shutdown();
  return 0;
} catch (std::exception const &error) {
  std::cerr << error.what() << '\n';
  return 1;
}
