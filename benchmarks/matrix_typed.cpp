// Typed probes share the same logical input within each representation group.
#include "matrix.hpp"
#include <algorithm>
#include <array>
#include <benchmark/benchmark.h>
#include <bit>
#include <cstddef>
#include <cstdint>
#include <dacoexec/bit.hpp>
#include <dacoexec/detail/support/endian.hpp>
#include <dacoexec/integer.hpp>
#include <dacoexec/numeric.hpp>
#include <dacoexec/packing.hpp>
#include <dacoexec/timeseries.hpp>
#include <filesystem>
#include <iterator>
#include <random>
#include <span>
#include <stdexcept>
#include <string>
#include <string_view>
#include <type_traits>
#include <utility>
#include <vector>

namespace {
using matrix::bytes;
using matrix::view;
using words = std::vector<std::uint64_t>;
using samples = std::vector<dacoexec::timeseries::sample>;
constexpr std::array datasets{ "constant", "monotone", "clustered", "entropy" };
constexpr std::array series{ "repeated", "changing" };
constexpr unsigned seed = 1729;
constexpr std::size_t count = 32768;
constexpr unsigned byte_bits = 8;

auto integers(std::string_view name) -> words
{
  std::mt19937_64 random(seed);
  constexpr std::size_t cluster_size = 128;
  constexpr std::uint64_t stride = 4096;
  constexpr std::uint64_t spread = 16;
  constexpr std::uint64_t mask = (std::uint64_t{ 1 } << 60U) - 1;
  words result(count, 1);
  for (std::size_t i = 0; i < count; ++i) {
    if (name == "monotone") { result.at(i) = i + 1; }
    if (name == "clustered") { result.at(i) += ((i / cluster_size) * stride) + (random() % spread); }
    if (name == "entropy") { result.at(i) = 1 + (random() % mask); }
  }
  return result;
}

auto signed_values(std::string_view name) -> std::vector<std::int64_t>
{
  auto const input = integers(name);
  std::vector<std::int64_t> output;
  output.reserve(count);
  for (auto value : input) {
    auto const item = static_cast<std::int64_t>(value);
    auto const signed_item = (value & 1U) != 0 ? -item : item;
    output.push_back(name == "monotone" ? item - static_cast<std::int64_t>(count / 2) : signed_item);
  }
  return output;
}

auto observations(std::string_view name) -> samples
{
  std::mt19937_64 random(seed);
  constexpr std::uint64_t initial = 0x3ff0000000000000ULL;
  constexpr std::uint64_t minimum_gap = 998;
  constexpr std::uint64_t range = 5;
  std::uint64_t timestamp = 0;
  samples result;
  result.reserve(count);
  for (std::size_t i = 0; i < count; ++i) {
    timestamp += minimum_gap + (random() % range);
    result.push_back({ .timestamp_ = timestamp, .value_bits_ = initial + (name == "changing" ? i : 0U) });
  }
  return result;
}

auto serialize(auto const &data) -> bytes
{
  bytes result;
  auto const append = [&](std::uint64_t word) -> void {
    auto const encoded = dacoexec::detail::support::write_le(word);
    result.insert(result.end(), encoded.begin(), encoded.end());
  };
  for (auto const &value : data) {
    if constexpr (requires { value.timestamp_; }) {
      append(value.timestamp_);
      append(value.value_bits_);
    } else {
      append(static_cast<std::uint64_t>(value));
    }
  }
  return result;
}

// Each vector-returning API copies its result to a reserved caller buffer.
// Measure the temporary result and workspace, releasing both inside timing.
template<class Item>
void owned(benchmark::State &state,
  bool inverse,
  std::vector<Item> const &plain,
  auto encode,
  auto decode,
  bool transform)
{
  using result_type = decltype(encode(std::span(plain)));
  result_type wire;
  constexpr std::size_t reserve_factor = 2;
  auto const size = sizeof(Item) * plain.size();
  wire.reserve((reserve_factor * size) / sizeof(typename result_type::value_type));
  std::vector<Item> restored;
  restored.reserve(plain.size());
  auto const forward = [&]() -> void {
    auto const result = encode(std::span(plain));
    wire.assign(result.begin(), result.end());
  };
  auto const backward = [&]() -> void {
    auto const result = decode(std::span(std::as_const(wire)));
    restored.assign(result.begin(), result.end());
  };
  matrix::run(state, inverse, size, forward, backward);
  if (plain != restored) { throw std::logic_error("Typed round trip failed"); }
  if (!transform) { matrix::sizes(state, wire.size(), size); }
}

void scalar(benchmark::State &state, bool inverse, auto const &plain, auto encode, auto decode)
{
  constexpr std::size_t worst_bytes = 17;
  bytes wire;
  wire.reserve(count * worst_bytes);
  std::size_t padding = 0;
  std::remove_cvref_t<decltype(plain)> restored(count);
  auto const forward = [&]() -> void {
    wire.clear();
    dacoexec::bit_writer writer(std::back_inserter(wire));
    for (auto item : plain) {
      if (!encode(writer, item).has_value()) { throw std::logic_error("Integer output failed"); }
    }
    auto const done = writer.finish();
    if (!done.has_value()) { throw std::logic_error("Integer padding failed"); }
    padding = *done.value_if();
  };
  auto const backward = [&]() -> void {
    // The supplied scalar decoders advance the bit reader.
    // NOLINTNEXTLINE(misc-const-correctness)
    dacoexec::bit_reader reader;
    if (!reader.reset(wire, (wire.size() * byte_bits) - padding).has_value()) {
      throw std::logic_error("Invalid bit count");
    }
    for (auto &item : restored) {
      auto const value = decode(reader);
      if (!value.has_value()) { throw std::logic_error("Invalid integer"); }
      item = *value.value_if();
    }
    if (reader.remaining_bits() != 0) { throw std::logic_error("Trailing bits"); }
  };
  constexpr auto size = count * sizeof(std::uint64_t);
  matrix::run(state, inverse, size, forward, backward);
  if (plain != restored) { throw std::logic_error("Integer round trip failed"); }
  matrix::sizes(state, wire.size(), size);
  state.counters["padding_bits"] = static_cast<double>(padding);
}

void add(std::string const &name, auto const &operation)
{
  for (bool const inverse : { false, true }) {
    benchmark::RegisterBenchmark(name + (inverse ? "/decode" : "/encode"),
      [=](benchmark::State &state) -> void {
        operation(state, inverse);
        state.SetItemsProcessed(state.iterations() * static_cast<std::int64_t>(count));
        state.counters["count"] = count;
      })
      ->Iterations(1)
      ->UseRealTime();
  }
}

void add_words(std::string const &name)
{
  namespace code = dacoexec::integer;
  namespace pack = dacoexec::packing;
  namespace numeric = dacoexec::numeric;
  auto const unsigned_code = [name](std::string const &label, auto write, auto read) -> void {
    add("integer/" + label + "/" + name,
      [=](benchmark::State &state, bool inverse) -> void { scalar(state, inverse, integers(name), write, read); });
  };
  unsigned_code(
    "uleb128", [](auto &out, auto item) -> auto { return code::write_uleb128(out, item); }, code::read_uleb128);
  unsigned_code("omega", [](auto &out, auto item) -> auto { return code::write_omega(out, item); }, code::read_omega);
  unsigned_code(
    "fibonacci", [](auto &out, auto item) -> auto { return code::write_fibonacci(out, item); }, code::read_fibonacci);
  unsigned_code(
    "exp-golomb",
    [](auto &out, auto item) -> auto { return code::write_exp_golomb(out, item, 0); },
    [](auto &reader) -> auto { return code::read_exp_golomb(reader, 0); });
  add("signed/sleb128/" + name, [=](benchmark::State &state, bool inverse) -> void {
    scalar(
      state,
      inverse,
      signed_values(name),
      [](auto &out, auto item) -> auto { return code::write_sleb128(out, item); },
      code::read_sleb128);
  });
  add("signed/zigzag/" + name, [=](benchmark::State &state, bool inverse) -> void {
    scalar(
      state,
      inverse,
      signed_values(name),
      [](auto &out, auto item) -> auto { return code::write_zigzag_uleb128(out, item); },
      code::read_zigzag_uleb128);
  });
  add("integer/pack/" + name, [=](benchmark::State &state, bool inverse) -> void {
    auto const plain = integers(name);
    auto const width = static_cast<std::size_t>(std::bit_width(std::ranges::max(plain)));
    state.counters["width"] = static_cast<double>(width);
    owned(
      state,
      inverse,
      plain,
      [=](auto data) -> bytes {
        bytes out(data.size() * sizeof(std::uint64_t));
        auto const size = pack::pack(data, width, out);
        if (!size.has_value()) { throw std::logic_error("Packing mismatch"); }
        out.resize(*size.value_if());
        return out;
      },
      [=](view data) -> words {
        words out(count);
        if (!pack::unpack(data, width, count, out).has_value()) { throw std::logic_error("Packing mismatch"); }
        return out;
      },
      false);
  });
  add("integer/for/" + name, [=](benchmark::State &state, bool inverse) -> void {
    owned(
      state,
      inverse,
      integers(name),
      [=](auto data) -> bytes {
        constexpr std::size_t frame_header = 9;
        constexpr std::size_t words_per_frame = 128;
        auto const frames = (data.size() + words_per_frame - 1) / words_per_frame;
        bytes out((data.size() * sizeof(std::uint64_t)) + (frame_header * frames));
        auto const size = pack::encode_for(data, out);
        if (!size.has_value()) { throw std::logic_error("Packing mismatch"); }
        out.resize(*size.value_if());
        return out;
      },
      [](view data) -> words {
        words out(count);
        if (!pack::decode_for(data, count, out).has_value()) { throw std::logic_error("Packing mismatch"); }
        return out;
      },
      false);
  });
  add("integer/simple8b/" + name, [=](benchmark::State &state, bool inverse) -> void {
    owned(
      state,
      inverse,
      integers(name),
      [=](auto data) -> bytes {
        bytes out(data.size() * sizeof(std::uint64_t));
        auto const size = pack::encode_simple8b(data, out);
        if (!size.has_value()) { throw std::logic_error("Packing mismatch"); }
        out.resize(*size.value_if());
        return out;
      },
      [](view data) -> words {
        words out(count);
        if (!pack::decode_simple8b(data, count, out).has_value()) { throw std::logic_error("Packing mismatch"); }
        return out;
      },
      false);
  });
  auto const predict = [name](std::string const &label, auto encode, auto decode) -> void {
    add("numeric/" + label + "/" + name, [=](benchmark::State &state, bool inverse) -> void {
      owned(state, inverse, integers(name), encode, decode, true);
    });
  };
  predict(
    "difference",
    [](auto data) -> words {
      words out(data.size());
      if (!numeric::differences(data, out).has_value()) { throw std::logic_error("Invalid numeric size"); }
      return out;
    },
    [](auto data) -> words {
      words out(data.size());
      if (!numeric::inverse_differences(data, out).has_value()) { throw std::logic_error("Invalid numeric size"); }
      return out;
    });
  predict(
    "second",
    [](auto data) -> words {
      words out(data.size());
      if (!numeric::second_differences(data, out).has_value()) { throw std::logic_error("Invalid numeric size"); }
      return out;
    },
    [](auto data) -> words {
      words out(data.size());
      if (!numeric::inverse_second_differences(data, out).has_value()) {
        throw std::logic_error("Invalid numeric size");
      }
      return out;
    });
  predict(
    "xor",
    [](auto data) -> words {
      words out(data.size());
      if (!numeric::xor_previous(data, out).has_value()) { throw std::logic_error("Invalid numeric size"); }
      return out;
    },
    [](auto data) -> words {
      words out(data.size());
      if (!numeric::inverse_xor_previous(data, out).has_value()) { throw std::logic_error("Invalid numeric size"); }
      return out;
    });
  auto const shuffle = [name](std::string const &label, auto encode, auto decode) -> void {
    add("numeric/" + label + "/" + name, [=](benchmark::State &state, bool inverse) -> void {
      owned(
        state,
        inverse,
        serialize(integers(name)),
        [=](view data) -> bytes {
          bytes out(data.size());
          if (!encode(data, sizeof(std::uint64_t), out).has_value()) { throw std::logic_error("Invalid plane size"); }
          return out;
        },
        [=](view data) -> bytes {
          bytes out(data.size());
          if (!decode(data, sizeof(std::uint64_t), out).has_value()) { throw std::logic_error("Invalid plane size"); }
          return out;
        },
        true);
    });
  };
  shuffle("byte-shuffle", numeric::byte_shuffle, numeric::byte_unshuffle);
  shuffle("bit-shuffle", numeric::bit_shuffle, numeric::bit_unshuffle);
}
}// namespace

void matrix::dump_typed(std::filesystem::path const &directory)
{
  for (std::string const name : datasets) {
    dump(directory / ("u64-" + name), serialize(integers(name)));
    dump(directory / ("i64-" + name), serialize(signed_values(name)));
  }
  for (auto const *name : series) { dump(directory / name, serialize(observations(name))); }
}

void matrix::register_typed()
{
  for (auto const *name : datasets) { add_words(name); }
  for (auto const *name : series) {
    add(std::string("timeseries/gorilla/") + name, [=](benchmark::State &state, bool inverse) -> void {
      owned(
        state,
        inverse,
        observations(name),
        [](auto data) -> bytes {
          constexpr std::size_t max_sample_bytes = 19;
          bytes out(max_sample_bytes * data.size());
          auto const length = dacoexec::timeseries::encode(data, out);
          if (!length.has_value()) { throw std::logic_error("Time series mismatch"); }
          out.resize(*length.value_if());
          return out;
        },
        [](view data) -> samples {
          samples out(count);
          if (!dacoexec::timeseries::decode(data, count, out).has_value()) {
            throw std::logic_error("Time series mismatch");
          }
          return out;
        },
        false);
    });
  }
}
