#include "error_test_utils.hpp"
#include "support/archive_cases.hpp"
#include <catch2/catch_test_macros.hpp>
#include <dacoexec/arithmetic.hpp>
#include <dacoexec/arithmetic_decoder.hpp>
#include <dacoexec/views.hpp>

#include <algorithm>
#include <array>
#include <iterator>
#include <ranges>
#include <span>
#include <sstream>
#include <string>
#include <vector>

// NOLINTBEGIN(cppcoreguidelines-avoid-magic-numbers,readability-magic-numbers)
using dac_reader = dacoexec::arithmetic::decoder;

namespace {
using bytes = std::vector<std::byte>;
namespace arithmetic = dacoexec::arithmetic;
using dacoexec::test::error_is;

struct sink
{
  bytes bytes_;

  void write(std::span<std::byte const> input) { bytes_.insert(bytes_.end(), input.begin(), input.end()); }
};

template<class R>
concept byte_source = requires(R &&source) { arithmetic::compress(std::forward<R>(source)); };
static_assert(byte_source<std::vector<char> &>);
static_assert(byte_source<std::vector<signed char> &>);
static_assert(byte_source<std::vector<unsigned char> &>);
static_assert(byte_source<std::vector<char8_t> &>);
static_assert(!byte_source<std::vector<int> &>);
static_assert(!byte_source<std::vector<bool> &>);
}// namespace

TEST_CASE("Arithmetic facade streams mixed frames and reports public statistics", "[arithmetic][facade]")
{
  for (auto size : { 0U, 1U, 4096U, 8199U }) {
    bytes input(size, std::byte{ 'A' });
    for (std::size_t i = 4096; i < std::min(input.size(), std::size_t{ 8192 }); ++i) {
      input[i] = static_cast<std::byte>(i % 256);
    }
    auto archive = arithmetic::compress(input, { .block_size_ = 4096 });
    CHECK(dacoexec::test::valid_archive<dac_reader>(archive) == input);
    sink encoded;
    auto encoding = arithmetic::compress_stream(input, encoded, { .block_size_ = 4096 });
    CHECK(encoded.bytes_ == archive);
    CHECK(encoding.input_bytes_ == input.size());
    CHECK(encoding.output_bytes_ == archive.size());
    CHECK(encoding.frames_ == (size + 4095) / 4096);
    bytes output;
    auto decoding = dacoexec::test::checked_stats(dacoexec::test::read_plain<dac_reader>(archive, output));
    CHECK(output == input);
    CHECK(decoding.input_bytes_ == archive.size());
    CHECK(decoding.output_bytes_ == input.size());
    CHECK(decoding.frames_ == encoding.frames_);
  }
  std::string const text = "single pass byte input";
  std::istringstream source(text);
  auto archive = arithmetic::compress(
    std::ranges::subrange(std::istreambuf_iterator<char>(source), std::istreambuf_iterator<char>()));
  std::ostringstream output;
  REQUIRE(dacoexec::test::read_archive<dac_reader>(archive, output, {}).has_value());
  CHECK(output.str() == text);
}

TEST_CASE("Arithmetic public entry points validate options and archives", "[arithmetic][facade]")
{
  bytes const input(4096, std::byte{ 'A' });
  auto archive = arithmetic::compress(input);
  for (auto coder : { static_cast<arithmetic::entropy_coder>(255) }) {
    sink output;
    REQUIRE_THROWS_MATCHES(arithmetic::compress_stream(bytes{}, output, { .coder_ = coder }),
      dacoexec::exception,
      error_is(dacoexec::errc::unsupported_coder));
    CHECK(output.bytes_.empty());
    REQUIRE_THROWS_MATCHES(dacoexec::views::encode::arithmetic({ .coder_ = coder }),
      dacoexec::exception,
      error_is(dacoexec::errc::unsupported_coder));
  }
  REQUIRE_THROWS_AS(arithmetic::compress(input, { .block_size_ = 0 }), dacoexec::exception);
  REQUIRE(dacoexec::test::archive_error<dac_reader>(archive, { .max_output_bytes_ = 4095 })
          == dacoexec::errc::output_limit_exceeded);
  REQUIRE(dacoexec::test::archive_error<dac_reader>(archive, { .max_frame_size_ = 4095 })
          == dacoexec::errc::output_limit_exceeded);
  archive.pop_back();
  REQUIRE(dacoexec::test::archive_error<dac_reader>(archive) == dacoexec::errc::truncated_archive);
}

TEST_CASE("Arithmetic views match streaming bytes and defer source consumption", "[arithmetic][views]")
{
  bytes input(8199, std::byte{ 'A' });
  std::size_t reads = 0;
  auto source = input | std::views::transform([&](std::byte value) {
    ++reads;
    return value;
  });
  auto encoded = source | dacoexec::views::encode::arithmetic({ .block_size_ = 4096 });
  auto cursor = encoded.begin();
  CHECK(reads == 0);
  bytes archive;
  std::ranges::copy(std::ranges::subrange(std::move(cursor), encoded.end()), std::back_inserter(archive));
  CHECK(reads == input.size());
  CHECK(archive == arithmetic::compress(input, { .block_size_ = 4096 }));
}

// NOLINTEND(cppcoreguidelines-avoid-magic-numbers,readability-magic-numbers)
