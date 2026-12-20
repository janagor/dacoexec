#include "error_test_utils.hpp"
#include <bit>
#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers.hpp>
#include <cstddef>
#include <cstdint>
#include <dacoexec/bit.hpp>
#include <dacoexec/error.hpp>
#include <dacoexec/integer.hpp>
#include <iterator>
#include <vector>

namespace {
namespace codes = dacoexec::integer;
using dacoexec::errc;
using dacoexec::exception;
using dacoexec::test::error_is;
using bytes = std::vector<std::byte>;
constexpr unsigned byte_bits = 8;
constexpr unsigned word_bits = 64;
constexpr unsigned max_bytes = 10;
constexpr int example = 624485;
constexpr std::byte payload{ 0x7f };
}// namespace

TEST_CASE("Canonical LEB128 examples and distinct ZigZag", "[integer]")
{
  bytes data;
  dacoexec::bit_writer out(std::back_inserter(data));
  codes::write_varint(out, example);
  codes::write_sleb128(out, -example);
  codes::write_zigzag_uleb128(out, -1);
  codes::write_sleb128(out, -1);
  CHECK(out.finish() == 0);
  CHECK(data
        == bytes{ std::byte{ 0xe5 },
          std::byte{ 0x8e },
          std::byte{ 0x26 },
          std::byte{ 0x9b },
          std::byte{ 0xf1 },
          std::byte{ 0x59 },
          std::byte{ 1 },
          std::byte{ 0x7f } });
  dacoexec::bit_reader reader(data, data.size() * byte_bits);
  CHECK(codes::read_uleb128(reader) == example);
  CHECK(codes::read_sleb128(reader) == -example);
  CHECK(codes::read_zigzag_uleb128(reader) == -1);
  CHECK(codes::read_sleb128(reader) == -1);
  CHECK(reader.remaining_bits() == 0);
}

TEST_CASE("LEB128 rejects redundant groups, impossible signs and continuation past ten octets", "[integer]")
{
  auto const invalid = error_is(errc::invalid_payload);
  auto const overflow = error_is(errc::numeric_overflow);
  auto const truncated = error_is(errc::truncated_input);
  for (auto byte : { std::byte{ 0x80 }, std::byte{ 0xff } }) {
    bytes data(max_bytes + 1, byte);
    for (unsigned length = 0; length < max_bytes * byte_bits; ++length) {
      dacoexec::bit_reader reader(data, length);
      CHECK_THROWS_MATCHES(codes::read_sleb128(reader), exception, truncated);
      dacoexec::bit_reader other(data, length);
      CHECK_THROWS_MATCHES(codes::read_varint(other), exception, truncated);
    }
    dacoexec::bit_reader too_long(data, data.size() * byte_bits);
    CHECK_THROWS_MATCHES(codes::read_varint(too_long), exception, overflow);
    CHECK(too_long.remaining_bits() == 8);
    data.at(max_bytes - 1) = std::byte{ 2 };
    dacoexec::bit_reader bad_high(data, data.size() * byte_bits);
    CHECK_THROWS_MATCHES(codes::read_uleb128(bad_high), exception, overflow);
    data.at(max_bytes - 1) = std::byte{ 1 };
    dacoexec::bit_reader bad_sign(data, data.size() * byte_bits);
    CHECK_THROWS_MATCHES(codes::read_sleb128(bad_sign), exception, overflow);
    data.at(max_bytes - 1) = std::byte{ 0 };
    dacoexec::bit_reader overlong(data, data.size() * byte_bits);
    CHECK_THROWS_MATCHES(codes::read_zigzag_uleb128(overlong), exception, invalid);
    data.at(max_bytes - 1) = byte & payload;
    dacoexec::bit_reader redundant(data, data.size() * byte_bits);
    CHECK_THROWS_MATCHES(codes::read_sleb128(redundant), exception, invalid);
  }
}

TEST_CASE("LEB128 signed and unsigned boundaries concatenate at any bit offset", "[integer]")
{
  for (unsigned offset = 0; offset < byte_bits; ++offset) {
    for (unsigned power = 0; power < word_bits; ++power) {
      auto const bit = std::uint64_t{ 1 } << power;
      for (auto value : { bit, bit - 1, ~bit, ~(bit - 1) }) {
        auto const signed_value = std::bit_cast<std::int64_t>(value);
        bytes data;
        dacoexec::bit_writer out(std::back_inserter(data));
        out.write_bits({ .value_ = 0, .bit_count_ = offset });
        codes::write_uleb128(out, value);
        codes::write_sleb128(out, signed_value);
        codes::write_zigzag_uleb128(out, signed_value);
        auto const padding = out.finish();
        dacoexec::bit_reader reader(data, (data.size() * byte_bits) - padding);
        CHECK(reader.read_bits(offset) == 0);
        CHECK(codes::read_varint(reader) == value);
        CHECK(codes::read_sleb128(reader) == signed_value);
        CHECK(codes::read_zigzag_uleb128(reader) == signed_value);
        CHECK(reader.remaining_bits() == 0);
      }
    }
  }
}
