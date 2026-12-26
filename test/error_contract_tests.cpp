#include "../fuzz_test/error_policy.hpp"
#include "support/archive_cases.hpp"
#include "support/encode_cases.hpp"
#include "support/integer_assertions.hpp"
#include <catch2/catch_test_macros.hpp>
#include <dacoexec/ans.hpp>
#include <dacoexec/bit.hpp>
#include <dacoexec/detail/codec/count.hpp>
#include <dacoexec/detail/codec/frame_header.hpp>
#include <dacoexec/detail/codec/native_fields.hpp>
#include <dacoexec/detail/integer_coding/write.hpp>
#include <dacoexec/error.hpp>
#include <dacoexec/huffman.hpp>
#include <dacoexec/huffman_decoder.hpp>
#include <dacoexec/integer.hpp>
#include <dacoexec/result.hpp>
#include <dacoexec/views.hpp>

#include <array>
#include <cstddef>
#include <cstdint>
#include <iterator>
#include <limits>
#include <ranges>
#include <span>
#include <sstream>
#include <stdexcept>
#include <string>
#include <system_error>
#include <utility>
#include <vector>

auto error_category_from_other_translation_unit() noexcept -> std::error_category const &;

namespace {
using dacoexec::errc;
using bytes = std::vector<std::byte>;

template<class Function> auto check_error(errc expected, Function &&operation) -> void
{
  try {
    std::forward<Function>(operation)();
    FAIL("Expected a dacoexec error");
  } catch (dacoexec::exception const &error) {
    CHECK(error.code() == expected);
    CHECK(&error.code().category() == &dacoexec::category());
  }
}

struct foreign_error : std::runtime_error
{
  foreign_error() : std::runtime_error("client failure") {}
};
}// namespace

TEST_CASE("Structured error values and messages are stable", "[error]")
{
  constexpr std::array codes{ errc::invalid_argument,
    errc::invalid_state,
    errc::invalid_archive,
    errc::truncated_archive,
    errc::invalid_frame,
    errc::invalid_payload,
    errc::checksum_mismatch,
    errc::output_limit_exceeded,
    errc::numeric_overflow,
    errc::io_error,
    errc::unsupported_coder,
    errc::capacity_exceeded,
    errc::truncated_input,
    errc::codeword_limit_exceeded,
    errc::input_limit_exceeded };
  constexpr std::array messages{ "Invalid argument",
    "Invalid state",
    "Invalid archive",
    "Truncated archive",
    "Invalid frame",
    "Invalid payload",
    "Checksum mismatch",
    "Output limit exceeded",
    "Numeric overflow",
    "I/O error",
    "Unsupported coder",
    "Capacity exceeded",
    "Truncated input",
    "Codeword limit exceeded",
    "Input limit exceeded" };
  CHECK(std::string(dacoexec::category().name()) == "dacoexec");
  CHECK(&dacoexec::category() == &error_category_from_other_translation_unit());
  for (std::size_t index = 0; index < codes.size(); ++index) {
    std::error_code const code = codes[index];
    CHECK(code.value() == static_cast<int>(index + 1));
    CHECK(code == codes[index]);
    CHECK(codes[index] == code);
    CHECK(code.message() == messages[index]);
    CHECK(code != std::make_error_code(std::errc::invalid_argument));
    dacoexec::exception const plain(codes[index]);
    CHECK(plain.code() == code);
    CHECK(std::string(plain.what()).find(messages[index]) != std::string::npos);
    try {
      throw dacoexec::exception(codes[index], "context");
    } catch (std::system_error const &error) {
      CHECK(error.code() == code);
      CHECK(std::string(error.what()).find("context") != std::string::npos);
    }
  }
  CHECK(dacoexec::category().message(0) == "Unknown dacoexec error");
  CHECK(dacoexec::category().message(-1) == "Unknown dacoexec error");
  CHECK(dacoexec::category().message(999) == "Unknown dacoexec error");
}

TEST_CASE("Archive errors distinguish framing checksum truncation and limits", "[error]")
{
  bytes const input{ std::byte{ 42 }, std::byte{ 43 } };
  for (bool ans : { false, true }) {
    auto archive = ans ? dacoexec::test::encode_bytes<dacoexec::ans::encode_options>(input, { .block_size_ = 1 })
                       : dacoexec::test::encode_bytes<dacoexec::huffman::encode_options>(input, { .block_size_ = 1 });
    auto expect = [&](errc expected, bytes const &data, bytes &output, std::uint64_t limit = 100) -> void {
      auto sink = std::back_inserter(output);
      auto const status = ans ? dacoexec::test::read_archive<dacoexec::ans::decoder>(data, sink, { 1, limit })
                              : dacoexec::test::read_archive<dacoexec::huffman::decoder>(data, sink, { 1, limit });
      REQUIRE(status.error_if());
      CHECK(status.error_if()->code_ == expected);
    };
    bytes output;
    auto damaged = archive;
    damaged[0] = std::byte{ 0 };
    expect(errc::invalid_archive, damaged, output);
    CHECK(output.empty());
    damaged = archive;
    damaged.resize(1);
    expect(errc::truncated_archive, damaged, output);
    CHECK(output.empty());
    auto const archive_header = dacoexec::detail::codec::native_archive_size;
    constexpr auto frame_header = dacoexec::detail::codec::frame_header_size;
    damaged = archive;
    damaged[archive_header] = std::byte{ 255 };
    expect(errc::invalid_frame, damaged, output);
    CHECK(output.empty());
    damaged = archive;
    // block_size_ = 1 makes each fixture frame RAW, with a one-byte payload.
    auto const second_frame = archive_header + frame_header + sizeof(input.front());
    damaged.at(second_frame + dacoexec::detail::codec::crc_field_offset) ^= std::byte{ 1 };
    expect(errc::checksum_mismatch, damaged, output);
    CHECK(output == bytes{ input[0] });
    output.clear();
    expect(errc::output_limit_exceeded, archive, output, 1);
    CHECK(output == bytes{ input[0] });
    output.clear();
    damaged = archive;
    damaged.push_back(std::byte{ 0 });
    expect(errc::invalid_archive, damaged, output);
    CHECK(output == input);
  }
}

TEST_CASE("Invalid options fail before publishing archive headers", "[error]")
{
  bytes const input{ std::byte{ 0 } };
  bytes output;
  auto const rejected = dacoexec::test::write_stream(
    input, std::back_inserter(output), dacoexec::huffman::encode_options{ .block_size_ = 0 });
  REQUIRE(rejected.error_if());
  CHECK(rejected.error_if()->code_ == errc::invalid_argument);
  CHECK(output.empty());
  auto const unknown = dacoexec::test::write_stream(input,
    std::back_inserter(output),
    dacoexec::ans::encode_options{ .coder_ = static_cast<dacoexec::ans::entropy_coder>(255) });
  REQUIRE(unknown.error_if());
  CHECK(unknown.error_if()->code_ == errc::unsupported_coder);
  auto const bad_log = dacoexec::test::write_stream(input,
    std::back_inserter(output),
    dacoexec::ans::encode_options{ .coder_ = dacoexec::ans::entropy_coder::tans, .table_log_ = 0 });
  REQUIRE(bad_log.error_if());
  CHECK(bad_log.error_if()->code_ == errc::invalid_argument);
  CHECK(output.empty());
}

TEST_CASE("Bit states limits overflow and stream failures carry error codes", "[error]")
{
  bytes output;
  dacoexec::bit_writer writer(std::back_inserter(output));
  constexpr unsigned invalid_width = 33;
  dacoexec::test::reject_integer(
    writer.write_bits({ .value_ = 0, .bit_count_ = invalid_width }), errc::invalid_argument);
  REQUIRE(writer.write_bit(true).has_value());
  REQUIRE(writer.finish().has_value());
  dacoexec::test::reject_integer(writer.write_bit(false), errc::invalid_state);
  dacoexec::bit_reader reader;
  REQUIRE(reader.reset(output, 1).has_value());
  auto const one = reader.read_bit();
  REQUIRE(one.value_if());
  CHECK(*one.value_if());
  auto const exhausted = reader.read_bit();
  REQUIRE(exhausted.error_if());
  CHECK(*exhausted.error_if() == dacoexec::failure{ errc::truncated_input, dacoexec::field::input, 1 });
  auto counter = std::numeric_limits<std::uint64_t>::max();
  auto const overflow = dacoexec::detail::codec::advance_count(counter, 1, dacoexec::field::output);
  REQUIRE(overflow.error_if());
  CHECK(overflow.error_if()->code_ == errc::numeric_overflow);
  CHECK(counter == std::numeric_limits<std::uint64_t>::max());
  std::ostringstream stream;
  stream.setstate(std::ios::badbit);
  check_error(errc::io_error,
    [&] { static_cast<void>(dacoexec::test::write_stream(output, stream, dacoexec::huffman::encode_options{})); });
}

TEST_CASE("Client exceptions pass through library boundaries unchanged", "[error]")
{
  bytes const input{ std::byte{ 0 } };
  auto source = input | std::views::transform([](auto) -> std::byte { throw foreign_error{}; });
  CHECK_THROWS_AS(dacoexec::test::encode_bytes<dacoexec::huffman::encode_options>(source), foreign_error);

  struct sink
  {
    auto write(std::span<std::byte const>) -> void { throw foreign_error{}; }
  } destination;

  CHECK_THROWS_AS(dacoexec::test::write_stream(input, destination, dacoexec::ans::encode_options{}), foreign_error);
  // Even a client exception in the dacoexec category must retain its own code.
  auto library_error_source = input | std::views::transform([](auto) -> std::byte {
    throw dacoexec::exception(errc::numeric_overflow, "client error");
  });
  check_error(errc::numeric_overflow,
    [&] { static_cast<void>(dacoexec::test::encode_bytes<dacoexec::ans::encode_options>(library_error_source)); });
}

TEST_CASE("Archive metadata validators translate internal argument errors", "[error]")
{
  constexpr auto singleton_symbol = std::byte{ 42 };
  constexpr auto symbol_index = std::to_integer<std::size_t>(singleton_symbol);
  bytes const input(4096, singleton_symbol);
  auto huffman = dacoexec::test::encode_bytes<dacoexec::huffman::encode_options>(input);
  constexpr auto metadata = dacoexec::detail::codec::native_archive_size + dacoexec::detail::codec::frame_header_size;
  // A singleton Huffman code must have length one.
  huffman.at(metadata + symbol_index) = std::byte{ 2 };
  CHECK(dacoexec::test::archive_error<dacoexec::huffman::decoder>(huffman) == errc::invalid_frame);
  for (auto coder : { dacoexec::ans::entropy_coder::rans, dacoexec::ans::entropy_coder::tans }) {
    auto ans = dacoexec::test::encode_bytes<dacoexec::ans::encode_options>(input, { .coder_ = coder });
    constexpr auto ans_metadata =
      dacoexec::detail::codec::native_archive_size + dacoexec::detail::codec::frame_header_size;
    ans.at(ans_metadata) = std::byte{ 0 };// Invalid model precision.
    CHECK(dacoexec::test::archive_error<dacoexec::ans::decoder>(ans) == errc::invalid_frame);
  }
}

TEST_CASE("Public integer primitives expose structured errors", "[error]")
{
  namespace integers = dacoexec::detail::integer_coding::checked;
  dacoexec::test::reject_integer(integers::gamma_bit_length(0), errc::invalid_argument);
  dacoexec::test::reject_integer(integers::golomb_bit_length(1, 0), errc::invalid_argument);
  dacoexec::test::reject_integer(integers::golomb_bit_length(UINT64_MAX, 1), errc::numeric_overflow);
  dacoexec::bit_reader reader;
  std::array<std::byte, 1> wire{};
  REQUIRE(reader.reset(wire, 1).has_value());
  auto const invalid = dacoexec::integer::read_golomb(reader, 0);
  REQUIRE(invalid.error_if());
  CHECK(invalid.error_if()->code_ == errc::invalid_argument);
  auto const missing = dacoexec::integer::read_gamma(reader);
  REQUIRE(missing.error_if());
  CHECK(*missing.error_if() == dacoexec::failure{ errc::truncated_input, dacoexec::field::input, 1 });
}

TEST_CASE("tANS payload bit count overflow is independent of output limits", "[error][tans]")
{
  namespace tans = dacoexec::detail::ans::tans;
  constexpr auto maximum = std::numeric_limits<std::uint32_t>::max();
  static_assert(*tans::bit_count(maximum, 0).value_if() == maximum);
  static_assert(*tans::bit_count(maximum - 1, 1).value_if() == maximum);
  CHECK(tans::bit_count(maximum, 1).error_if()->code_ == errc::numeric_overflow);
  CHECK(tans::bit_count(maximum - 1, 2).error_if()->code_ == errc::numeric_overflow);
}

TEST_CASE("Fuzz rejection policies admit only expected input failures", "[error][fuzz]")
{
  using namespace dacoexec::fuzz;
  for (int value = 1; value <= static_cast<int>(errc::codeword_limit_exceeded); ++value) {
    auto const code = static_cast<errc>(value);
    bool const payload = code == errc::invalid_payload;
    bool const limit = code == errc::output_limit_exceeded;
    bool const framing = code == errc::invalid_archive || code == errc::truncated_archive || code == errc::invalid_frame
                         || code == errc::checksum_mismatch;
    CHECK(expected_archive_error(code) == (framing || payload || limit));
    CHECK(expected_ans_block_error(code) == payload);
  }
  std::error_code const foreign(6, std::generic_category());
  CHECK_FALSE(expected_archive_error(foreign));
  CHECK_FALSE(expected_ans_block_error(foreign));
}

TEST_CASE("Result diagnostics use the native error category", "[error]")
{
  constexpr dacoexec::failure diagnostic{ errc::invalid_argument, dacoexec::field::limits };
  static_assert(noexcept(dacoexec::make_error_code(diagnostic)));
  auto const code = dacoexec::make_error_code(diagnostic);
  CHECK(&code.category() == &error_category_from_other_translation_unit());
  CHECK(code == errc::invalid_argument);
  CHECK(code != std::make_error_code(std::errc::invalid_argument));
  CHECK(dacoexec::make_error_code({ static_cast<errc>(999), dacoexec::field::input }).message()
        == "Unknown dacoexec error");
}
