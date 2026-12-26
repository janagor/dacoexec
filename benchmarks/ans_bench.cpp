#include "../test/support/ans_cases.hpp"
#include "../test/support/ans_frames.hpp"
#include "../test/support/archive_cases.hpp"
#include "../test/support/encode_cases.hpp"
#include "../test/support/huffman_frames.hpp"
#include <benchmark/benchmark.h>
#include <cstdint>
#include <cstdlib>
#include <dacoexec/ans.hpp>
#include <dacoexec/detail/codec/native_fields.hpp>
#include <dacoexec/huffman.hpp>
#include <dacoexec/huffman_decoder.hpp>
#include <fstream>
#include <iterator>
#include <random>
#include <span>
#include <utility>
#include <vector>

namespace {
namespace payload_test = dacoexec::test::ans_payload;

auto corpus(std::size_t size, unsigned alphabet) -> std::vector<std::byte>
{
  std::mt19937 random(42);
  std::vector<std::byte> input(size);
  for (auto &value : input) { value = static_cast<std::byte>(random() % alphabet); }
  return input;
}

// Parse an archive once, outside the timed loop. Percentages count data frames
// (not bytes); an empty archive has zero for every percentage.
void report_frames(benchmark::State &state, std::span<std::byte const> archive, bool huffman)
{
  std::size_t raw = 0;
  std::size_t rans = 0;
  std::size_t rans4 = 0;
  std::size_t tans = 0;
  std::size_t canonical = 0;
  if (huffman) {
    for (auto const &frame : dacoexec::test::dhf_headers(archive)) {
      if (frame.kind_ == dacoexec::detail::codec::native_kind::raw) {
        ++raw;
      } else {
        ++canonical;
      }
    }
  } else {
    for (auto const &frame : dacoexec::test::dan_headers(archive)) {
      switch (frame.kind_) {
      case dacoexec::detail::codec::native_kind::raw:
        ++raw;
        break;
      case dacoexec::detail::codec::native_kind::compressed:
        ++rans;
        break;
      case dacoexec::detail::codec::native_kind::third:
        ++rans4;
        break;
      case dacoexec::detail::codec::native_kind::alternate:
        ++tans;
        break;
      case dacoexec::detail::codec::native_kind::fourth:
      case dacoexec::detail::codec::native_kind::end:
        break;
      }
    }
  }
  auto const total = raw + rans + rans4 + tans + canonical;
  auto const percent = [total](std::size_t count) {
    return total == 0 ? 0.0 : 100.0 * static_cast<double>(count) / static_cast<double>(total);
  };
  state.counters["frames"] = static_cast<double>(total);
  state.counters["raw_frame_pct"] = percent(raw);
  state.counters["rans_frame_pct"] = percent(rans);
  state.counters["rans4_frame_pct"] = percent(rans4);
  state.counters["tans_frame_pct"] = percent(tans);
  state.counters["huffman_frame_pct"] = percent(canonical);
}

auto ans_coder(std::int64_t selection) -> dacoexec::ans::entropy_coder
{
  using coder = dacoexec::ans::entropy_coder;
  if (selection == 0) { return coder::rans; }
  if (selection == 1) { return coder::tans; }
  return coder::rans4;
}

void archive(benchmark::State &state)
{
  auto input = corpus(static_cast<std::size_t>(state.range(0)), static_cast<unsigned>(state.range(1)));
  auto const coder = state.range(2);
  std::vector<std::byte> encoded;
  for (auto iteration : state) {
    static_cast<void>(iteration);
    auto output =
      coder == 2 ? dacoexec::test::encode_bytes<dacoexec::huffman::encode_options>(input)
                 : dacoexec::test::encode_bytes<dacoexec::ans::encode_options>(input, { .coder_ = ans_coder(coder) });
    benchmark::DoNotOptimize(output.data());
    encoded = std::move(output);
  }
  state.SetBytesProcessed(state.iterations() * static_cast<std::int64_t>(input.size()));
  state.counters["archive_bytes"] = static_cast<double>(encoded.size());
  report_frames(state, encoded, coder == 2);
}

void table_setup(benchmark::State &state)
{
  dacoexec::detail::model::frequency_table counts{};
  auto const table_log = static_cast<unsigned>(state.range(0));
  auto const alphabet = static_cast<unsigned>(state.range(1));
  bool const skewed = state.range(2) != 0;
  for (unsigned symbol = 0; symbol < alphabet; ++symbol) { counts.at(symbol) = skewed && symbol == 0 ? 1000000U : 1U; }
  auto model = dacoexec::test::entropy::from_counts(counts, table_log);
  for (auto iteration : state) {
    static_cast<void>(iteration);
    dacoexec::detail::ans::tans::inverse table;
    payload_test::valid(table.build(model));
    benchmark::DoNotOptimize(table);
  }
}

void archive_decode(benchmark::State &state)
{
  auto input = corpus(static_cast<std::size_t>(state.range(0)), 17);
  auto const coder = state.range(1);
  auto encoded = coder == 2
                   ? dacoexec::test::encode_bytes<dacoexec::huffman::encode_options>(input)
                   : dacoexec::test::encode_bytes<dacoexec::ans::encode_options>(input, { .coder_ = ans_coder(coder) });
  for (auto iteration : state) {
    static_cast<void>(iteration);
    auto decoded = coder == 2 ? dacoexec::test::valid_archive<dacoexec::huffman::decoder>(
                                  encoded, { dacoexec::huffman::encode_options{}.block_size_ })
                              : dacoexec::test::valid_archive<dacoexec::ans::decoder>(encoded);
    benchmark::DoNotOptimize(decoded.data());
  }
  report_frames(state, encoded, coder == 2);
  state.counters["archive_bytes"] = static_cast<double>(encoded.size());
  state.SetBytesProcessed(state.iterations() * static_cast<std::int64_t>(input.size()));
}

void frequency_count(benchmark::State &state)
{
  auto input = corpus(static_cast<std::size_t>(state.range(0)), 17);
  for (auto iteration : state) {
    static_cast<void>(iteration);
    auto counts = dacoexec::test::entropy::count(input);
    benchmark::DoNotOptimize(counts);
  }
}

void normalization(benchmark::State &state)
{
  auto input = corpus(static_cast<std::size_t>(state.range(0)), 17);
  auto counts = dacoexec::test::entropy::count(input);
  for (auto iteration : state) {
    static_cast<void>(iteration);
    auto model = dacoexec::test::entropy::from_counts(counts, 10);
    benchmark::DoNotOptimize(model);
  }
}

// These include output allocation and bit packing, but reuse an immutable table.
void symbol_encode(benchmark::State &state)
{
  auto input = corpus(static_cast<std::size_t>(state.range(0)), static_cast<unsigned>(state.range(1)));
  auto model = dacoexec::test::entropy::from_counts(dacoexec::test::entropy::count(input), 10);
  dacoexec::detail::ans::tans::inverse table;
  payload_test::valid(table.build(model));
  for (auto iteration : state) {
    static_cast<void>(iteration);
    auto payload = payload_test::pack_table(input, table);
    benchmark::DoNotOptimize(payload.data());
  }
  state.SetBytesProcessed(state.iterations() * static_cast<std::int64_t>(input.size()));
}

void symbol_decode(benchmark::State &state)
{
  auto input = corpus(static_cast<std::size_t>(state.range(0)), static_cast<unsigned>(state.range(1)));
  auto model = dacoexec::test::entropy::from_counts(dacoexec::test::entropy::count(input), 10);
  dacoexec::detail::ans::tans::inverse table;
  payload_test::valid(table.build(model));
  auto payload = payload_test::pack_table(input, table);
  dacoexec::detail::ans::tans::transitions rows;
  payload_test::valid(rows.build(model, 0));
  for (auto iteration : state) {
    static_cast<void>(iteration);
    auto decoded = payload_test::decode_table(payload, rows, model.total(), input.size());
    benchmark::DoNotOptimize(decoded.data());
  }
  state.SetBytesProcessed(state.iterations() * static_cast<std::int64_t>(input.size()));
}

// Optional real-file runs use the complete file, loaded outside the timing loop.
void file_archive(benchmark::State &state, bool decoding)
{
  auto const *path = std::getenv("DACOEXEC_BENCHMARK_INPUT");
  if (path == nullptr) {
    state.SkipWithError("Set DACOEXEC_BENCHMARK_INPUT");
    return;
  }
  std::ifstream source(path, std::ios::binary);
  if (!source) {
    state.SkipWithError("Cannot open benchmark input");
    return;
  }
  std::vector<char> chars{ std::istreambuf_iterator<char>{ source }, std::istreambuf_iterator<char>{} };
  if (source.bad()) {
    state.SkipWithError("Cannot read benchmark input");
    return;
  }
  auto const input = std::as_bytes(std::span{ chars });
  auto const coder = state.range(0);
  auto encode = [&] {
    return coder == 2
             ? dacoexec::test::encode_bytes<dacoexec::huffman::encode_options>(input)
             : dacoexec::test::encode_bytes<dacoexec::ans::encode_options>(input, { .coder_ = ans_coder(coder) });
  };
  std::vector<std::byte> encoded;
  if (decoding) { encoded = encode(); }
  std::size_t archive_size = encoded.size();
  for (auto iteration : state) {
    static_cast<void>(iteration);
    std::vector<std::byte> output;
    if (decoding) {
      output = coder == 2 ? dacoexec::test::valid_archive<dacoexec::huffman::decoder>(
                              encoded, { dacoexec::huffman::encode_options{}.block_size_ })
                          : dacoexec::test::valid_archive<dacoexec::ans::decoder>(encoded);
    } else {
      output = encode();
    }
    benchmark::DoNotOptimize(output.data());
    if (!decoding) {
      archive_size = output.size();
      encoded = std::move(output);
    }
  }
  state.SetBytesProcessed(state.iterations() * static_cast<std::int64_t>(input.size()));
  state.counters["archive_bytes"] = static_cast<double>(archive_size);
  report_frames(state, encoded, coder == 2);
}

BENCHMARK(frequency_count)->Arg(4096)->Arg(65536)->Arg(1048576)->Repetitions(5)->ReportAggregatesOnly();
BENCHMARK(normalization)->Arg(4096)->Arg(65536)->Arg(1048576)->Repetitions(5)->ReportAggregatesOnly();
BENCHMARK(symbol_encode)
  ->ArgsProduct({ { 4096, 65536, 1048576 }, { 2, 17, 256 } })
  ->Repetitions(5)
  ->ReportAggregatesOnly();
BENCHMARK(symbol_decode)
  ->ArgsProduct({ { 4096, 65536, 1048576 }, { 2, 17, 256 } })
  ->Repetitions(5)
  ->ReportAggregatesOnly();
BENCHMARK(table_setup)
  ->ArgsProduct({ { 8, 9, 10, 11, 12 }, { 1, 2, 17, 256 }, { 0, 1 } })
  ->Repetitions(5)
  ->ReportAggregatesOnly();
BENCHMARK(archive_decode)
  ->ArgsProduct({ { 4096, 65536, 1048576 }, { 0, 1, 2, 3 } })
  ->Repetitions(5)
  ->ReportAggregatesOnly();
BENCHMARK(archive)
  ->ArgsProduct({ { 4096, 65536, 1048576 }, { 2, 17, 256 }, { 0, 1, 2, 3 } })
  ->Repetitions(5)
  ->ReportAggregatesOnly();
}// namespace

int main(int argc, char **argv)
{
  if (std::getenv("DACOEXEC_BENCHMARK_INPUT") != nullptr) {
    benchmark::RegisterBenchmark("file_archive_encode", [](benchmark::State &state) { file_archive(state, false); })
      ->Arg(0)
      ->Arg(1)
      ->Arg(2)
      ->Arg(3)
      ->Repetitions(5)
      ->ReportAggregatesOnly();
    benchmark::RegisterBenchmark("file_archive_decode", [](benchmark::State &state) { file_archive(state, true); })
      ->Arg(0)
      ->Arg(1)
      ->Arg(2)
      ->Arg(3)
      ->Repetitions(5)
      ->ReportAggregatesOnly();
  }
  benchmark::Initialize(&argc, argv);
  if (benchmark::ReportUnrecognizedArguments(argc, argv)) { return 1; }
  benchmark::RunSpecifiedBenchmarks();
  benchmark::Shutdown();
}
