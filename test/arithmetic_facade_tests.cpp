#include "support/encode_cases.hpp"

#include "support/archive_cases.hpp"
#include <catch2/catch_test_macros.hpp>
#include <dacoexec/arithmetic.hpp>
#include <dacoexec/arithmetic_decoder.hpp>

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

struct sink
{
  bytes bytes_;

  void write(std::span<std::byte const> input) { bytes_.insert(bytes_.end(), input.begin(), input.end()); }
};

}// namespace

TEST_CASE("Arithmetic facade streams mixed frames and reports public statistics", "[arithmetic][facade]")
{
  for (auto size : { 0U, 1U, 4096U, 8199U }) {
    bytes input(size, std::byte{ 'A' });
    for (std::size_t i = 4096; i < std::min(input.size(), std::size_t{ 8192 }); ++i) {
      input[i] = static_cast<std::byte>(i % 256);
    }
    auto archive = dacoexec::test::encode_bytes<dacoexec::arithmetic::encode_options>(input, { .block_size_ = 4096 });
    CHECK(dacoexec::test::valid_archive<dac_reader>(archive) == input);
    sink encoded;
    auto encoding = dacoexec::test::encode_checked<arithmetic::encode_options>(input, encoded, { .block_size_ = 4096 });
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
  auto archive = dacoexec::test::encode_bytes<dacoexec::arithmetic::encode_options>(
    std::ranges::subrange(std::istreambuf_iterator<char>(source), std::istreambuf_iterator<char>()));
  std::ostringstream output;
  REQUIRE(dacoexec::test::read_archive<dac_reader>(archive, output, {}).has_value());
  CHECK(output.str() == text);
}

TEST_CASE("Arithmetic public entry points validate options and archives", "[arithmetic][facade]")
{
  bytes const input(4096, std::byte{ 'A' });
  auto archive = dacoexec::test::encode_bytes<dacoexec::arithmetic::encode_options>(input);
  for (auto coder : { static_cast<arithmetic::entropy_coder>(255) }) {
    sink output;
    auto const rejected =
      dacoexec::test::write_stream<arithmetic::encode_options>(bytes{}, output, { .coder_ = coder });
    REQUIRE(rejected.error_if());
    CHECK(*rejected.error_if() == dacoexec::failure{ dacoexec::errc::unsupported_coder, dacoexec::field::method });
    CHECK(output.bytes_.empty());
  }
  REQUIRE(dacoexec::test::archive_error<dac_reader>(archive, { .max_output_bytes_ = 4095 })
          == dacoexec::errc::output_limit_exceeded);
  REQUIRE(dacoexec::test::archive_error<dac_reader>(archive, { .max_frame_size_ = 4095 })
          == dacoexec::errc::output_limit_exceeded);
  archive.pop_back();
  REQUIRE(dacoexec::test::archive_error<dac_reader>(archive) == dacoexec::errc::truncated_archive);
}

TEST_CASE("Arithmetic input and output limits reject incomplete archives", "[arithmetic][facade]")
{
  bytes const plain(1024, std::byte{ 1 });
  using options = arithmetic::encode_options;
  auto const wire = dacoexec::test::encode_bytes<options>(plain);
  sink output;
  auto const limited = dacoexec::test::write_stream<options>(plain, output, { .max_output_bytes_ = wire.size() - 1 });
  REQUIRE(limited.error_if());
  REQUIRE(limited.error_if()->code_ == dacoexec::errc::output_limit_exceeded);
  CHECK(std::ranges::equal(output.bytes_, std::span(wire).first(wire.size() - 13)));
  sink prefix;
  auto const excess = dacoexec::test::write_stream<options>(plain, prefix, { .max_input_bytes_ = plain.size() - 1 });
  REQUIRE(excess.error_if());
  CHECK(excess.error_if()->code_ == dacoexec::errc::input_limit_exceeded);
  CHECK(prefix.bytes_.size() == 8);
}

// NOLINTEND(cppcoreguidelines-avoid-magic-numbers,readability-magic-numbers)
