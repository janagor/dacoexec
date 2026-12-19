#ifndef DACOEXEC_TEST_ARCHIVE_CONTRACT_HPP
#define DACOEXEC_TEST_ARCHIVE_CONTRACT_HPP

#include "error_test_utils.hpp"
#include <algorithm>
#include <bit>
#include <catch2/catch_message.hpp>
#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers.hpp>
#include <cstddef>
#include <cstdint>
#include <dacoexec/error.hpp>
#include <exception>
#include <iterator>
#include <limits>
#include <random>
#include <ranges>
#include <span>
#include <sstream>
#include <string>
#include <vector>

namespace dacoexec::test::archive {
using bytes = std::vector<std::byte>;
constexpr std::size_t archive_header = 8;
constexpr std::size_t frame_header = 13;
constexpr std::size_t crc_offset = 9;
constexpr std::size_t default_block = 1U << 20U;
constexpr std::size_t max_block = 16U << 20U;

// Complete archives keep codec-specific tags and metadata in the fixtures.
// RAW contains one byte. compressed_ contains one frame encoding plain_.
struct known_archives
{
  bytes empty_;
  bytes raw_;
  bytes compressed_;
  bytes plain_;
};

template<class Options,
  class Limits,
  class Compress,
  class Decompress,
  class Write,
  class Read,
  class Encode,
  class Decode>
struct facade
{
  Options options_;
  Limits limits_;
  Compress compress_;
  Decompress decompress_;
  Write compress_stream_;
  Read decompress_stream_;
  Encode encode_;
  Decode decode_;
};

// Clang 16 needs an explicit deduction guide for aggregates.
template<class... Args> facade(Args...) -> facade<Args...>;

inline auto collect(auto range) -> bytes
{
  bytes result;
  std::ranges::copy(range, std::back_inserter(result));
  return result;
}

struct span_sink
{
  bytes data_;

  void write(std::span<std::byte const> chunk) { data_.insert(data_.end(), chunk.begin(), chunk.end()); }
};

inline void check_round_trip(auto const &api, auto options, bytes const &plain, bytes const &wire)
{
  CAPTURE(plain.size(), options.block_size_);
  auto const frames = (plain.size() + options.block_size_ - 1) / options.block_size_;
  CHECK(api.decompress_(wire, api.limits_) == plain);
  CHECK(collect(plain | api.encode_(options)) == wire);
  CHECK(collect(wire | api.decode_(api.limits_)) == plain);

  bytes encoded;
  auto const written = api.compress_stream_(plain, std::back_inserter(encoded), options);
  CHECK(encoded == wire);
  CHECK(written.input_bytes_ == plain.size());
  CHECK(written.output_bytes_ == wire.size());
  CHECK(written.frames_ == frames);
  span_sink decoded;
  auto const read = api.decompress_stream_(wire, decoded, api.limits_);
  CHECK(decoded.data_ == plain);
  CHECK(read.input_bytes_ == wire.size());
  CHECK(read.output_bytes_ == plain.size());
  CHECK(read.frames_ == frames);
}

inline void check_inputs(auto const &api)
{
  constexpr std::size_t small_block = 257;
  constexpr unsigned alphabet_size = 256;
  constexpr unsigned random_seed = 42;
  bytes alphabet;
  for (unsigned value = 0; value < alphabet_size; ++value) { alphabet.push_back(static_cast<std::byte>(value)); }
  bytes alternating(2 * small_block);
  for (std::size_t i = 1; i < alternating.size(); i += 2) { alternating.at(i) = std::byte{ 1 }; }
  bytes random((2 * small_block) + 1);
  std::mt19937 engine{ random_seed };
  std::ranges::generate(random, [&]() -> std::byte { return static_cast<std::byte>(engine() % alphabet_size); });
  std::string const text = "A quick test of archive framing.\n";
  auto const characters = std::as_bytes(std::span(text));
  for (auto size : { std::size_t{ 1 }, small_block, default_block, max_block }) {
    auto options = api.options_;
    options.block_size_ = size;
    auto check = [&](bytes const &plain) -> void {
      check_round_trip(api, options, plain, api.compress_(plain, options));
    };
    check({});
    check({ std::byte{ 1 } });
    check({ characters.begin(), characters.end() });
    if (size == 1) { continue; }
    check(alphabet);
    check(bytes(small_block, std::byte{ 0 }));
    check(alternating);
    check(random);
  }
}

// A short valid prefix must never be treated as a complete stream.
inline void check_truncation(auto const &api, bytes const &wire)
{
  for (std::size_t length = 0; length < wire.size(); ++length) {
    CAPTURE(length, wire.size());
    auto const prefix = std::span(wire).first(length);
    CHECK_THROWS_MATCHES(api.decompress_(prefix, api.limits_), exception, error_is(errc::truncated_archive));
  }
}

inline void check_corruption(auto const &api, known_archives const &known)
{
  check_truncation(api, known.empty_);
  check_truncation(api, known.raw_);
  check_truncation(api, known.compressed_);
  auto const reject = [&](bytes wire, std::size_t offset, std::byte replacement, errc code) -> void {
    CAPTURE(offset, code);
    REQUIRE(wire.at(offset) != replacement);
    wire.at(offset) = replacement;
    CHECK_THROWS_MATCHES(api.decompress_(wire, api.limits_), exception, error_is(code));
  };
  reject(known.raw_, 0, std::byte{ 0 }, errc::invalid_archive);
  for (std::size_t index = 4; index < archive_header; ++index) {
    reject(known.raw_, index, std::byte{ 1 }, errc::invalid_archive);
  }
  constexpr std::byte unknown_tag{ 0xfe };
  reject(known.raw_, archive_header, unknown_tag, errc::invalid_frame);
  for (auto offset : { 1U, 5U, 9U }) {
    reject(known.empty_, archive_header + offset, std::byte{ 1 }, errc::invalid_frame);
  }
  for (auto offset : { 1U, 5U }) {
    reject(known.raw_, archive_header + offset, std::byte{ 0 }, errc::invalid_frame);
    reject(known.raw_, archive_header + offset, std::byte{ 2 }, errc::invalid_frame);
    // 0x01000001 exceeds the format limit, even with no body available.
    auto oversized = known.raw_;
    oversized.resize(archive_header + frame_header);
    reject(oversized, archive_header + offset + 3, std::byte{ 1 }, errc::invalid_frame);
  }
  auto const body = archive_header + frame_header;
  reject(known.raw_, body, known.raw_.at(body) ^ std::byte{ 1 }, errc::checksum_mismatch);
  auto trailing = known.empty_;
  trailing.push_back(std::byte{ 0 });
  CHECK_THROWS_MATCHES(api.decompress_(trailing, api.limits_), exception, error_is(errc::invalid_archive));
  CHECK_THROWS_MATCHES(collect(trailing | api.decode_(api.limits_)), exception, error_is(errc::invalid_archive));
}

inline void check_publication(auto const &api, bytes const &wire, bytes const &first, auto limits, errc expected)
{
  CHECK_THROWS_MATCHES(api.decompress_(wire, limits), exception, error_is(expected));
  bytes written;
  CHECK_THROWS_MATCHES(
    api.decompress_stream_(wire, std::back_inserter(written), limits), exception, error_is(expected));
  CHECK(written == first);
  auto decoded = wire | api.decode_(limits);
  bytes yielded;
  CHECK_THROWS_MATCHES(std::ranges::copy(decoded, std::back_inserter(yielded)), exception, error_is(expected));
  CHECK(yielded == first);
  CHECK(decoded.begin() == decoded.end());
}

inline void check_limits(auto const &api, known_archives const &known, bytes const &mixed, bytes const &plain)
{
  auto limits = api.limits_;
  limits.max_output_bytes_ = 0;
  CHECK(api.decompress_(known.empty_, limits).empty());
  check_publication(api, known.compressed_, {}, limits, errc::output_limit_exceeded);
  limits.max_output_bytes_ = plain.size() - 1;
  check_publication(api, mixed, known.plain_, limits, errc::output_limit_exceeded);
  for (auto extra : { 0U, 1U }) {
    limits.max_output_bytes_ = plain.size() + extra;
    limits.max_frame_size_ = known.plain_.size() + extra;
    CHECK(api.decompress_(mixed, limits) == plain);
  }
  limits.max_frame_size_ = known.plain_.size() - 1;
  check_publication(api, mixed, {}, limits, errc::output_limit_exceeded);
  // A valid but over-budget header must fail before reading or staging the body.
  auto const header = std::span(known.compressed_).first(archive_header + frame_header);
  CHECK_THROWS_MATCHES(api.decompress_(header, limits), exception, error_is(errc::output_limit_exceeded));
}

struct source_failure : std::exception
{
};

struct sink_failure : std::exception
{
};

struct failing_sink
{
  static void write([[maybe_unused]] std::span<std::byte const> chunk) { throw sink_failure{}; }
};

inline void check_failures(auto const &api, known_archives const &known)
{
  auto source =
    known.raw_ | std::views::transform([]([[maybe_unused]] std::byte value) -> std::byte { throw source_failure{}; });
  failing_sink sink;
  for (auto invalid : { std::size_t{ 0 }, max_block + 1 }) {
    auto options = api.options_;
    options.block_size_ = invalid;
    auto limits = api.limits_;
    limits.max_frame_size_ = invalid;
    CHECK_THROWS_MATCHES(api.compress_stream_(source, sink, options), exception, error_is(errc::invalid_argument));
    CHECK_THROWS_MATCHES(api.decompress_stream_(source, sink, limits), exception, error_is(errc::invalid_argument));
    CHECK_THROWS_MATCHES(api.encode_(options), exception, error_is(errc::invalid_argument));
    CHECK_THROWS_MATCHES(api.decode_(limits), exception, error_is(errc::invalid_argument));
  }
  CHECK_THROWS_AS(api.compress_(source, api.options_), source_failure);
  CHECK_THROWS_AS(api.decompress_(source, api.limits_), source_failure);
  CHECK_THROWS_AS(api.compress_stream_(known.plain_, sink, api.options_), sink_failure);
  CHECK_THROWS_AS(api.decompress_stream_(known.compressed_, sink, api.limits_), sink_failure);
}

template<class Byte> auto as_input(bytes const &data) -> std::vector<Byte>
{
  std::vector<Byte> result;
  for (auto value : data) { result.push_back(std::bit_cast<Byte>(value)); }
  return result;
}

inline void check_io(auto const &api)
{
  bytes const sample{ std::byte{ 0 }, std::byte{ 0xff }, std::byte{ 0x80 }, std::byte{ ' ' } };
  auto const wire = api.compress_(sample, api.options_);
  auto const typed = [&]<class Byte>([[maybe_unused]] Byte tag) -> void {
    auto const input = as_input<Byte>(sample);
    auto const archive = as_input<Byte>(wire);
    CHECK(api.compress_(input, api.options_) == wire);
    CHECK(api.decompress_(archive, api.limits_) == sample);
  };
  typed(char{});
  typed(static_cast<signed char>(0));
  typed(static_cast<unsigned char>(0));
  typed(char8_t{});

  using cursor = std::istreambuf_iterator<char>;
  auto const chars = as_input<char>(sample);
  std::istringstream input(std::string(chars.begin(), chars.end()));
  auto single_pass = std::ranges::subrange(cursor(input), cursor{});
  std::ostringstream encoded;
  static_cast<void>(api.compress_stream_(single_pass, encoded, api.options_));
  CHECK(std::ranges::equal(encoded.str(), as_input<char>(wire)));
  std::istringstream archive(encoded.str());
  auto stream = std::ranges::subrange(cursor(archive), cursor{});
  std::ostringstream decoded;
  static_cast<void>(api.decompress_stream_(stream, decoded, api.limits_));
  CHECK(decoded.str() == input.str());
  span_sink output;
  static_cast<void>(api.compress_stream_(sample, output, api.options_));
  CHECK(output.data_ == wire);
}

inline void check_contract(auto const &api, known_archives const &known)
{
  REQUIRE(known.empty_.size() == archive_header + frame_header);
  REQUIRE(known.raw_.size() == archive_header + (2 * frame_header) + 1);
  REQUIRE(known.compressed_.size() > archive_header + (2 * frame_header));
  REQUIRE(known.plain_.size() > 1);
  CHECK(api.options_.block_size_ == default_block);
  CHECK(api.limits_.max_frame_size_ == max_block);
  CHECK(api.limits_.max_output_bytes_ == std::numeric_limits<std::uint64_t>::max());
  auto options = api.options_;
  options.block_size_ = known.plain_.size();
  auto const check = [&](bytes const &plain, bytes const &wire) -> void {
    CHECK(api.compress_(plain, options) == wire);
    check_round_trip(api, options, plain, wire);
  };
  check({}, known.empty_);
  check(known.plain_, known.compressed_);

  // Splice whole frozen frames, including metadata, without parsing or re-encoding them.
  auto mixed = known.compressed_;
  auto plain = known.plain_;
  auto const second = mixed.size() - frame_header;
  mixed.resize(second);
  mixed.insert(mixed.end(), known.raw_.begin() + archive_header, known.raw_.end());
  plain.push_back(known.raw_.at(archive_header + frame_header));
  check(plain, mixed);
  check_limits(api, known, mixed, plain);
  auto damaged = mixed;
  damaged.at(second + crc_offset) ^= std::byte{ 1 };
  check_publication(api, damaged, known.plain_, api.limits_, errc::checksum_mismatch);
  mixed.pop_back();
  check_publication(api, mixed, plain, api.limits_, errc::truncated_archive);

  auto two_blocks = known.compressed_;
  two_blocks.insert(two_blocks.end() - frame_header,
    known.compressed_.begin() + archive_header,
    known.compressed_.end() - frame_header);
  plain = known.plain_;
  plain.insert(plain.end(), known.plain_.begin(), known.plain_.end());
  check(plain, two_blocks);
  two_blocks.at(second + crc_offset) ^= std::byte{ 1 };
  check_publication(api, two_blocks, known.plain_, api.limits_, errc::checksum_mismatch);
  check_corruption(api, known);
  check_failures(api, known);
  check_inputs(api);
  check_io(api);
}
}// namespace dacoexec::test::archive
#endif
