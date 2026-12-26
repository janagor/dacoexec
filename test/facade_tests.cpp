#include "support/archive_cases.hpp"
#include "support/encode_cases.hpp"
#include <catch2/catch_test_macros.hpp>
#include <dacoexec/ans.hpp>
#include <dacoexec/bit.hpp>
#include <dacoexec/error.hpp>
#include <dacoexec/huffman.hpp>
#include <dacoexec/huffman_decoder.hpp>
#include <dacoexec/integer.hpp>
#include <dacoexec/views.hpp>

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <iterator>
#include <ranges>
#include <sstream>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

namespace {
constexpr std::size_t partial_block_size = 511;
constexpr std::uint64_t sample_integer = 13;
constexpr std::uint64_t long_unary_integer = 1024;
constexpr unsigned byte_bits = 8;
constexpr std::uint64_t unary_limit = 128;
}// namespace

TEST_CASE("Public codecs round trip complete archives with bounded streaming output", "[facade]")
{
  std::string const text(4096, 'a');
  auto input = text | std::views::transform([](char value) -> char { return value; });
  SECTION("Huffman")
  {
    auto archive =
      dacoexec::test::encode_bytes<dacoexec::huffman::encode_options>(input, { .block_size_ = partial_block_size });
    auto decoded = dacoexec::test::valid_archive<dacoexec::huffman::decoder>(archive);
    CHECK(decoded == std::vector<std::byte>(text.size(), std::byte{ 'a' }));
    std::ostringstream stream;
    auto statistics =
      dacoexec::test::checked_stats(dacoexec::test::read_archive<dacoexec::huffman::decoder>(archive, stream, {}));
    CHECK(stream.str() == text);
    CHECK(statistics.frames_ == 9);
    CHECK(statistics.input_bytes_ == archive.size());
    CHECK(statistics.output_bytes_ == text.size());
    CHECK(dacoexec::test::archive_error<dacoexec::huffman::decoder>(archive, { .max_output_bytes_ = 100 })
          == dacoexec::errc::output_limit_exceeded);
    archive.pop_back();
    CHECK(dacoexec::test::archive_error<dacoexec::huffman::decoder>(archive) == dacoexec::errc::truncated_archive);
  }
  SECTION("ANS")
  {
    std::vector<std::byte> archive;
    auto statistics = dacoexec::test::checked_stats(dacoexec::test::write_stream(
      input, std::back_inserter(archive), dacoexec::ans::encode_options{ .block_size_ = partial_block_size }));
    CHECK(statistics.frames_ == 9);
    CHECK(statistics.input_bytes_ == text.size());
    CHECK(statistics.output_bytes_ == archive.size());
    auto decoded = dacoexec::test::valid_archive<dacoexec::ans::decoder>(archive);
    CHECK(decoded == std::vector<std::byte>(text.size(), std::byte{ 'a' }));
    CHECK(dacoexec::test::archive_error<dacoexec::ans::decoder>(archive, { .max_output_bytes_ = 100 })
          == dacoexec::errc::output_limit_exceeded);
    archive.push_back(std::byte{ 0 });
    CHECK(dacoexec::test::archive_error<dacoexec::ans::decoder>(archive) == dacoexec::errc::invalid_archive);
  }
}

TEST_CASE("Public codecs handle empty input and validate options before sink writes", "[facade]")
{
  std::vector<std::byte> empty;
  CHECK(dacoexec::test::valid_archive<dacoexec::huffman::decoder>(
    dacoexec::test::encode_bytes<dacoexec::huffman::encode_options>(empty))
      .empty());
  CHECK(dacoexec::test::valid_archive<dacoexec::ans::decoder>(
    dacoexec::test::encode_bytes<dacoexec::ans::encode_options>(empty))
      .empty());
  std::ostringstream sink;
  auto const rejected =
    dacoexec::test::write_stream(empty, sink, dacoexec::huffman::encode_options{ .block_size_ = 0 });
  REQUIRE(rejected.error_if());
  CHECK(rejected.error_if()->code_ == dacoexec::errc::invalid_argument);
  CHECK(sink.str().empty());
  CHECK(dacoexec::test::write_stream(empty, sink, dacoexec::ans::encode_options{ .block_size_ = 0 }).error_if()->code_
        == dacoexec::errc::invalid_argument);
  CHECK(sink.str().empty());
  CHECK(dacoexec::test::archive_error<dacoexec::huffman::decoder>(empty) == dacoexec::errc::truncated_archive);
  CHECK(dacoexec::test::archive_error<dacoexec::ans::decoder>(empty) == dacoexec::errc::truncated_archive);
}

TEST_CASE("Public integer operations compose on a shared bit cursor", "[facade]")
{
  std::array<std::uint64_t, 4> values{ 0, 1, sample_integer, long_unary_integer };
  std::vector<std::byte> bytes;
  dacoexec::bit_writer writer(std::back_inserter(bytes));
  REQUIRE(dacoexec::integer::write_rice_sequence(writer, values, 3).has_value());
  auto const done = writer.finish();
  REQUIRE(done.value_if());
  auto const padding = *done.value_if();
  dacoexec::bit_reader reader;
  REQUIRE(reader.reset(bytes, (bytes.size() * byte_bits) - padding).has_value());
  decltype(values) decoded{};
  REQUIRE(dacoexec::integer::read_rice_sequence(reader, values.size(), decoded, 3, { .max_unary_bits_ = unary_limit })
      .has_value());
  CHECK(decoded == values);
  CHECK(reader.remaining_bits() == 0);
}
