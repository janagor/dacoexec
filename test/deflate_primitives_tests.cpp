#include "error_test_utils.hpp"
#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers.hpp>
#include <cstddef>
#include <dacoexec/detail/deflate/bits.hpp>
#include <dacoexec/detail/io/output_sink.hpp>
#include <dacoexec/error.hpp>
#include <iterator>
#include <vector>

namespace {
namespace raw = dacoexec::detail::deflate;
using dacoexec::errc;
using dacoexec::exception;
using dacoexec::test::error_is;
using bytes = std::vector<std::byte>;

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
      writer.write(prefix, offset);
      if (width != 0 && width < field_bits) {
        writer.write_code(value, width);
        oracle.append(value, true, width);
      }
      writer.write(value, width);
      oracle.append(value, false, width);
      CHECK(writer.position() == oracle.position_);
      writer.align();
      CHECK(writer.position() == oracle.output_.size() * byte_bits);
      CHECK(actual == oracle.output_);
      raw::bit_reader reader(oracle.output_);
      CHECK(reader.read(offset) == prefix);
      if (width != 0 && width < field_bits) {
        unsigned code = 0;
        for (unsigned bit = 0; bit < width; ++bit) { code = (code << 1U) | reader.read(1); }
        CHECK(code == value);
      }
      CHECK(reader.read(width) == value);
      CHECK(reader.position() == oracle.position_);
      reader.align();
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
  raw::bit_reader reader(input);
  CHECK(reader.read(1) == 1);
  reader.align();
  reader.align();
  CHECK_FALSE(reader.empty());
  CHECK(reader.read(raw::octet) == 1);
  CHECK(reader.read(0) == 0);
  CHECK_THROWS_MATCHES(reader.read(1), exception, error_is(errc::truncated_input));
  raw::bit_reader short_reader(input);
  CHECK(short_reader.read(1) == 1);
  CHECK_THROWS_MATCHES(short_reader.read(short_width + 1), exception, error_is(errc::invalid_argument));
  CHECK_THROWS_MATCHES(short_reader.read(short_width), exception, error_is(errc::truncated_input));
  bytes output;
  dacoexec::detail::io::iterator_sink sink(std::back_inserter(output));
  raw::bit_writer writer(sink);
  CHECK_THROWS_MATCHES(writer.write(0, short_width + 1), exception, error_is(errc::invalid_argument));
  CHECK_THROWS_MATCHES(writer.write(2, 1), exception, error_is(errc::invalid_argument));
  CHECK_THROWS_MATCHES(writer.write_code(0, 0), exception, error_is(errc::invalid_argument));
  CHECK_THROWS_MATCHES(writer.write_code(0, short_width), exception, error_is(errc::invalid_argument));
  CHECK_THROWS_MATCHES(writer.write_code(2, 1), exception, error_is(errc::invalid_argument));
  CHECK(writer.position() == 0);
  CHECK(output.empty());
}
