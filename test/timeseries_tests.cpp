#include "error_test_utils.hpp"
#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers.hpp>
#include <cstddef>
#include <cstdint>
#include <dacoexec/bit.hpp>
#include <dacoexec/detail/timeseries/timestamp.hpp>
#include <dacoexec/detail/timeseries/value.hpp>
#include <dacoexec/error.hpp>
#include <iterator>
#include <limits>
#include <vector>

namespace {
namespace fields = dacoexec::detail::timeseries;
using dacoexec::errc;
using dacoexec::exception;
using dacoexec::test::error_is;
using bytes = std::vector<std::byte>;
constexpr auto maximum = std::numeric_limits<std::uint64_t>::max();
}// namespace

// NOLINTBEGIN(readability-magic-numbers,cppcoreguidelines-avoid-magic-numbers) Wire boundary examples.
TEST_CASE("Timestamp changes use shortest signed fields", "[timeseries]")
{
  for (auto const width : { 7U, 9U, 12U, 64U }) {
    auto const limit = std::uint64_t{ 1 } << (width - 1);
    for (auto const delta : { fields::change{ .magnitude_ = limit, .negative_ = true },
           fields::change{ .magnitude_ = limit - 1, .negative_ = false } }) {
      bytes encoded;
      dacoexec::bit_writer writer(std::back_inserter(encoded));
      fields::write_change(writer, delta);
      auto const padding = writer.finish();
      auto const prefix = 2U + (width > 7 ? 1U : 0U) + (width > 9 ? 1U : 0U);
      CHECK((encoded.size() * 8) - padding == width + prefix);
      dacoexec::bit_reader reader(encoded, width + prefix);
      auto const result = fields::read_change(reader);
      CHECK(result.negative_ == delta.negative_);
      CHECK(result.magnitude_ == delta.magnitude_);
    }
  }
  bytes encoded;
  dacoexec::bit_writer writer(std::back_inserter(encoded));
  CHECK_THROWS_MATCHES(fields::write_change(writer, { maximum, true }), exception, error_is(errc::numeric_overflow));
  CHECK_THROWS_MATCHES(
    fields::write_change(writer, { (maximum / 2) + 1, false }), exception, error_is(errc::numeric_overflow));
}

TEST_CASE("Value windows persist across unchanged samples and reuse contained XOR bits", "[timeseries]")
{
  // 0x90 opens bits 7..4, then 0x10 and 0x80 both fit that original window.
  std::vector<std::uint64_t> const words{ 0, 0x90, 0x90, 0x80, 0, maximum, 0 };
  fields::values encoder;
  bytes wire;
  dacoexec::bit_writer writer(std::back_inserter(wire));
  for (auto bits : words) { encoder.write(writer, bits); }
  auto const padding = writer.finish();
  CHECK((wire.size() * 8) - padding == 64 + 18 + 1 + 6 + 6 + 78 + 66);
  dacoexec::bit_reader reader(wire, (wire.size() * 8) - padding);
  fields::values decoder;
  for (auto bits : words) { CHECK(decoder.read(reader) == bits); }
  CHECK(reader.remaining_bits() == 0);
}

TEST_CASE("Value windows reject reuse before definition and impossible width sums", "[timeseries]")
{
  for (auto tag : { std::byte{ 0x80 }, std::byte{ 0xff } }) {
    bytes wire(8);
    wire.push_back(tag);
    wire.push_back(std::byte{ 0xff });
    dacoexec::bit_reader reader(wire, 80);
    fields::values decoder;
    CHECK(decoder.read(reader) == 0);
    CHECK_THROWS_MATCHES(decoder.read(reader), exception, error_is(errc::invalid_payload));
  }
}

// NOLINTEND(readability-magic-numbers,cppcoreguidelines-avoid-magic-numbers)
