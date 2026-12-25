#include "error_test_utils.hpp"
#include "support/field_checks.hpp"
#include <array>
#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers.hpp>
#include <cstddef>
#include <dacoexec/detail/deflate/bits.hpp>
#include <dacoexec/detail/deflate/codes.hpp>
#include <dacoexec/detail/deflate/huffman.hpp>
#include <dacoexec/detail/io/output_sink.hpp>
#include <dacoexec/error.hpp>
#include <iterator>
#include <vector>

namespace {
using dacoexec::test::field_value;
using dacoexec::test::field_error;
namespace raw = dacoexec::detail::deflate;
using dacoexec::errc;
using dacoexec::exception;
using dacoexec::test::error_is;
using bytes = std::vector<std::byte>;
constexpr std::byte all_bits{ 0xff };

struct bit_oracle
{
  bytes output_;
  unsigned position_ = 0;

  void append(unsigned value, bool code, unsigned width)
  {
    constexpr unsigned byte_bits = 8;
    for (unsigned index = 0; index < width; ++index) {
      auto const offset = position_++ % byte_bits;
      if (offset == 0) { output_.push_back(std::byte{}); }
      auto const shift = code ? width - 1 - index : index;
      if (((value >> shift) & 1U) != 0) { output_.back() |= std::byte{ 1 } << offset; }
    }
  }
};
}// namespace

TEST_CASE("DEFLATE fields and Huffman words agree with a single-bit oracle at every offset", "[deflate]")
{
  constexpr unsigned pattern = 0xad63;
  constexpr unsigned byte_bits = 8;
  constexpr unsigned field_bits = 16;
  for (unsigned offset = 0; offset < byte_bits; ++offset) {
    for (unsigned width = 0; width <= field_bits; ++width) {
      auto const prefix = (1U << offset) - 1U;
      auto const value = pattern & ((1U << width) - 1U);
      bit_oracle oracle;
      oracle.append(prefix, false, offset);
      bytes actual;
      dacoexec::detail::io::iterator_sink sink(std::back_inserter(actual));
      raw::bit_writer writer(sink);
      REQUIRE(writer.write(prefix, offset).has_value());
      if (width != 0 && width < field_bits) {
        REQUIRE(writer.write_code(value, width).has_value());
        oracle.append(value, true, width);
      }
      REQUIRE(writer.write(value, width).has_value());
      oracle.append(value, false, width);
      CHECK(writer.position() == oracle.position_);
      REQUIRE(writer.align().has_value());
      CHECK(writer.position() == oracle.output_.size() * byte_bits);
      CHECK(actual == oracle.output_);
      dacoexec::test::deflate_fields reader(oracle.output_);
      CHECK(field_value(reader.read(offset)) == prefix);
      if (width != 0 && width < field_bits) {
        unsigned code = 0;
        for (unsigned bit = 0; bit < width; ++bit) { code = (code << 1U) | field_value(reader.read(1)); }
        CHECK(code == value);
      }
      CHECK(field_value(reader.read(width)) == value);
      CHECK(reader.position() == oracle.position_);
      REQUIRE(reader.align().has_value());
      CHECK(reader.position() == writer.position());
      CHECK(reader.empty());
    }
  }
}

TEST_CASE("DEFLATE alignment leaves the next byte untouched and fields are bounded", "[deflate]")
{
  constexpr unsigned short_width = 16;
  constexpr unsigned ones = 0xff;
  bytes input{ std::byte{ ones }, std::byte{ 1 } };
  dacoexec::test::deflate_fields reader(input);
  CHECK(field_value(reader.read(1)) == 1);
  REQUIRE(reader.align().has_value());
  REQUIRE(reader.align().has_value());
  CHECK_FALSE(reader.empty());
  CHECK(field_value(reader.read(raw::octet)) == 1);
  CHECK(field_value(reader.read(0)) == 0);
  CHECK(field_error(reader.read(1)) == errc::truncated_input);
  dacoexec::test::deflate_fields short_reader(input);
  CHECK(field_value(short_reader.read(1)) == 1);
  CHECK(field_error(short_reader.read(short_width + 1)) == errc::invalid_argument);
  CHECK(field_error(short_reader.read(short_width)) == errc::truncated_input);
  bytes output;
  dacoexec::detail::io::iterator_sink sink(std::back_inserter(output));
  raw::bit_writer writer(sink);
  CHECK(dacoexec::test::field_error(writer.write(0, short_width + 1)) == errc::invalid_argument);
  CHECK(dacoexec::test::field_error(writer.write(2, 1)) == errc::invalid_argument);
  CHECK(dacoexec::test::field_error(writer.write_code(0, 0)) == errc::invalid_argument);
  CHECK(dacoexec::test::field_error(writer.write_code(0, short_width)) == errc::invalid_argument);
  CHECK(dacoexec::test::field_error(writer.write_code(2, 1)) == errc::invalid_argument);
  CHECK(writer.position() == 0);
  CHECK(output.empty());
}

namespace {
using raw::alphabet;
using raw::huffman_tree;

void verify_symbol(huffman_tree const &tree, unsigned symbol, raw::codeword expected)
{
  bit_oracle oracle;
  oracle.append(expected.bits_, true, expected.width_);
  dacoexec::test::deflate_fields reader(oracle.output_);
  CHECK(field_value(reader.symbol(tree.table())) == symbol);
  CHECK(reader.position() == expected.width_);
  auto const actual = tree.code(symbol);
  CHECK(actual.width_ == expected.width_);
  CHECK(actual.bits_ == expected.bits_);
}

void check_reserved(huffman_tree const &tree, unsigned symbol, raw::codeword expected)
{
  bit_oracle oracle;
  oracle.append(expected.bits_, true, expected.width_);
  dacoexec::test::deflate_fields reader(oracle.output_);
  CHECK(field_error(reader.symbol(tree.table())) == errc::invalid_payload);
  CHECK_THROWS_MATCHES(tree.code(symbol), exception, error_is(errc::invalid_payload));
}
}// namespace

TEST_CASE("DEFLATE fixed trees match every RFC code including reserved positions", "[deflate]")
{
  constexpr unsigned first_long = 144;
  constexpr unsigned first_short = 256;
  constexpr unsigned last_group = 280;
  constexpr unsigned first_reserved = 286;
  constexpr unsigned first_code = 0x30;
  constexpr unsigned first_long_code = 0x190;
  constexpr unsigned last_group_code = 0xc0;
  constexpr unsigned short_width = 7;
  constexpr unsigned middle_width = 8;
  constexpr unsigned long_width = 9;
  for (unsigned symbol = 0; symbol < first_long; ++symbol) {
    verify_symbol(raw::fixed_literals, symbol, { .bits_ = first_code + symbol, .width_ = middle_width });
  }
  for (unsigned symbol = first_long; symbol < first_short; ++symbol) {
    verify_symbol(
      raw::fixed_literals, symbol, { .bits_ = first_long_code + symbol - first_long, .width_ = long_width });
  }
  for (unsigned symbol = first_short; symbol < last_group; ++symbol) {
    verify_symbol(raw::fixed_literals, symbol, { .bits_ = symbol - first_short, .width_ = short_width });
  }
  for (unsigned symbol = last_group; symbol < raw::literal_count; ++symbol) {
    raw::codeword const expected{ .bits_ = last_group_code + symbol - last_group, .width_ = middle_width };
    if (symbol >= first_reserved) {
      check_reserved(raw::fixed_literals, symbol, expected);
    } else {
      verify_symbol(raw::fixed_literals, symbol, expected);
    }
  }
  constexpr unsigned reserved_distance = 30;
  constexpr unsigned distance_width = 5;
  for (unsigned symbol = 0; symbol < raw::distance_count; ++symbol) {
    raw::codeword const expected{ .bits_ = symbol, .width_ = distance_width };
    if (symbol >= reserved_distance) {
      check_reserved(raw::fixed_distances, symbol, expected);
    } else {
      verify_symbol(raw::fixed_distances, symbol, expected);
    }
  }
}

TEST_CASE("DEFLATE canonical codes follow length then symbol order", "[deflate]")
{
  // RFC 1951 section 3.2.2, ABCDEFGH.
  constexpr std::array widths{ 3U, 3U, 3U, 3U, 3U, 2U, 4U, 4U };
  constexpr std::array expected{ 2U, 3U, 4U, 5U, 6U, 0U, 14U, 15U };
  huffman_tree const tree(alphabet::code_length, widths);
  for (unsigned symbol = 0; symbol < widths.size(); ++symbol) {
    verify_symbol(tree, symbol, { .bits_ = expected.at(symbol), .width_ = widths.at(symbol) });
  }
  std::array<unsigned, raw::max_code_bits + 1> deep{};
  for (unsigned depth = 1; depth <= raw::max_code_bits; ++depth) { deep.at(depth - 1) = depth; }
  deep.back() = raw::max_code_bits;
  huffman_tree const distances(alphabet::distance, deep);
  verify_symbol(
    distances, raw::max_code_bits, { .bits_ = (1U << raw::max_code_bits) - 1, .width_ = raw::max_code_bits });
  bytes partial{ all_bits };
  dacoexec::test::deflate_fields reader(partial);
  CHECK(field_error(reader.symbol(distances.table())) == errc::truncated_input);
}

TEST_CASE("DEFLATE only permits the defined incomplete alphabets", "[deflate]")
{
  constexpr std::array empty{ 0U };
  constexpr std::array singleton{ 0U, 1U };
  constexpr std::array too_long{ 1U, 16U };
  constexpr std::array overlong_header{ 1U, 8U };
  constexpr std::array oversubscribed{ 1U, 2U, 2U, 3U };
  constexpr std::array incomplete{ 2U, 2U };
  constexpr std::array<unsigned, raw::distance_count + 1> oversized{};
  constexpr std::array<unsigned, raw::code_length_count + 1> oversized_header{};
  CHECK_THROWS_MATCHES(huffman_tree(alphabet::code_length, empty), exception, error_is(errc::invalid_payload));
  CHECK_THROWS_MATCHES(huffman_tree(alphabet::code_length, singleton), exception, error_is(errc::invalid_payload));
  CHECK_THROWS_MATCHES(
    huffman_tree(alphabet::code_length, overlong_header), exception, error_is(errc::invalid_payload));
  CHECK_THROWS_MATCHES(
    huffman_tree(alphabet::code_length, oversized_header), exception, error_is(errc::invalid_payload));
  CHECK_THROWS_MATCHES(huffman_tree(alphabet::distance, too_long), exception, error_is(errc::invalid_payload));
  CHECK_THROWS_MATCHES(huffman_tree(alphabet::distance, oversubscribed), exception, error_is(errc::invalid_payload));
  CHECK_THROWS_MATCHES(huffman_tree(alphabet::distance, incomplete), exception, error_is(errc::invalid_payload));
  CHECK_THROWS_MATCHES(huffman_tree(alphabet::distance, oversized), exception, error_is(errc::invalid_payload));
  std::array<unsigned, raw::end_of_block + 1> literals{};
  literals.front() = 1;
  CHECK_THROWS_MATCHES(huffman_tree(alphabet::literal_length, literals), exception, error_is(errc::invalid_payload));
  literals.back() = 2;
  CHECK_THROWS_MATCHES(huffman_tree(alphabet::literal_length, literals), exception, error_is(errc::invalid_payload));
  literals.front() = 0;
  CHECK_THROWS_MATCHES(huffman_tree(alphabet::literal_length, literals), exception, error_is(errc::invalid_payload));
  literals.back() = 1;
  huffman_tree const end_only(alphabet::literal_length, literals);
  huffman_tree const distance(alphabet::distance, singleton);
  verify_symbol(end_only, raw::end_of_block, { .bits_ = 0, .width_ = 1 });
  verify_symbol(distance, 1, { .bits_ = 0, .width_ = 1 });
  bytes invalid{ std::byte{ 3 } };
  dacoexec::test::deflate_fields reader(invalid);
  huffman_tree const none(alphabet::distance, empty);
  CHECK(field_error(reader.symbol(none.table())) == errc::invalid_payload);
  CHECK(reader.position() == 0);
  CHECK(field_error(reader.symbol(distance.table())) == errc::invalid_payload);
  CHECK(field_error(reader.symbol(end_only.table())) == errc::invalid_payload);
  CHECK_THROWS_MATCHES(end_only.code(0), exception, error_is(errc::invalid_payload));
}

namespace {
// Enumerate the RFC groups independently of the implementation's base table.
struct group
{
  unsigned width_;
  unsigned size_;
};

void check_group(auto const &table, unsigned symbol, unsigned &base, group bounds)
{
  for (unsigned extra = 0; extra < bounds.size_; ++extra) {
    auto const value = base + extra;
    auto const code = table.encode(value);
    CHECK(code.symbol_ == symbol);
    CHECK(code.extra_ == extra);
    CHECK(code.width_ == bounds.width_);
    bit_oracle oracle;
    oracle.append(extra, false, bounds.width_);
    dacoexec::test::deflate_fields reader(oracle.output_);
    CHECK(field_value(reader.match(table, symbol)) == value);
    CHECK(reader.position() == bounds.width_);
  }
  base += bounds.size_;
}
}// namespace

TEST_CASE("DEFLATE maps every match length and distance to the prescribed extra bits", "[deflate]")
{
  constexpr unsigned first_length = 257;
  constexpr unsigned last_length = 285;
  constexpr unsigned zero_extra_lengths = 8;
  constexpr unsigned distance_symbols = 30;
  unsigned base = 3;
  for (unsigned symbol = first_length; symbol < last_length; ++symbol) {
    auto const index = symbol - first_length;
    auto const width = index < zero_extra_lengths ? 0U : (index / 4) - 1;
    auto const size = (1U << width) - static_cast<unsigned>(symbol + 1 == last_length);
    check_group(raw::lengths, symbol, base, { .width_ = width, .size_ = size });
  }
  check_group(raw::lengths, last_length, base, { .width_ = 0, .size_ = 1 });
  constexpr unsigned after_lengths = 259;
  CHECK(base == after_lengths);
  base = 1;
  for (unsigned symbol = 0; symbol < distance_symbols; ++symbol) {
    auto const width = symbol < 4 ? 0U : (symbol / 2) - 1;
    check_group(raw::distances, symbol, base, { .width_ = width, .size_ = 1U << width });
  }
  constexpr unsigned after_distances = 32769;
  CHECK(base == after_distances);
  CHECK_THROWS_MATCHES(raw::lengths.encode(2), exception, error_is(errc::invalid_argument));
  CHECK_THROWS_MATCHES(raw::lengths.encode(after_lengths), exception, error_is(errc::invalid_argument));
  CHECK_THROWS_MATCHES(raw::distances.encode(0), exception, error_is(errc::invalid_argument));
  CHECK_THROWS_MATCHES(raw::distances.encode(after_distances), exception, error_is(errc::invalid_argument));
  bytes extra{ all_bits };
  dacoexec::test::deflate_fields reader(extra);
  CHECK(field_error(reader.match(raw::lengths, first_length - 1)) == errc::invalid_payload);
  CHECK(field_error(reader.match(raw::lengths, last_length + 1)) == errc::invalid_payload);
  CHECK(field_error(reader.match(raw::distances, distance_symbols)) == errc::invalid_payload);
  CHECK(field_error(reader.match(raw::lengths, last_length - 1)) == errc::invalid_payload);
  CHECK(field_error(reader.match(raw::distances, distance_symbols - 1)) == errc::truncated_input);
}
