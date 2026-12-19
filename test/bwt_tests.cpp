#include "error_test_utils.hpp"
#include <algorithm>
#include <catch2/catch_message.hpp>
#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers.hpp>
#include <cstddef>
#include <cstdint>
#include <dacoexec/detail/bwt/transform.hpp>
#include <dacoexec/error.hpp>
#include <limits>
#include <utility>
#include <vector>

namespace {
namespace impl = dacoexec::detail::bwt;
using std::byte;
using bytes = std::vector<byte>;

// Materialize each rotation and break ties by offset independently of the prefix sorter.
auto check_rotations(bytes input) -> void
{
  std::vector<std::pair<bytes, std::uint32_t>> rows;
  for (std::uint32_t start = 0; start < input.size(); ++start) {
    rows.emplace_back(input, start);
    std::ranges::rotate(input, input.begin() + 1);
  }
  std::ranges::sort(rows);
  std::vector<std::uint32_t> offsets;
  bytes last;
  std::uint32_t primary = 0;
  for (auto const &[rotation, offset] : rows) {
    if (offset == 0) { primary = static_cast<std::uint32_t>(offsets.size()); }
    offsets.push_back(offset);
    last.push_back(rotation.back());
  }
  REQUIRE(impl::rotation_order(input) == offsets);
  auto const result = impl::transform(input);
  REQUIRE(result.last_column_ == last);
  REQUIRE(result.primary_index_ == primary);
  REQUIRE(impl::inverse(last, primary) == input);
}
}// namespace

TEST_CASE("BWT matches sorted cyclic rotations for every binary block through length ten", "[bwt]")
{
  constexpr unsigned max_length = 10;
  for (unsigned length = 0; length <= max_length; ++length) {
    for (unsigned pattern = 0; pattern < (1U << length); ++pattern) {
      CAPTURE(length, pattern);
      bytes input(length);
      for (unsigned i = 0; i < length; ++i) { input.at(i) = static_cast<byte>((pattern >> i) & 1U); }
      check_rotations(input);
    }
  }
}

TEST_CASE("BWT records the primary row without adding a sentinel", "[bwt]")
{
  constexpr byte byte_a{ 'a' };
  constexpr byte byte_b{ 'b' };
  constexpr byte byte_n{ 'n' };
  auto const result = impl::transform(bytes{ byte_b, byte_a, byte_n, byte_a, byte_n, byte_a });
  CHECK(result.last_column_ == bytes{ byte_n, byte_n, byte_b, byte_a, byte_a, byte_a });
  CHECK(result.primary_index_ == 3);
  constexpr byte high{ 255 };
  check_rotations({ high, byte{}, byte_b, high, byte{}, byte_b });
  check_rotations({ byte_b, byte_a, byte_b, byte_a, byte_b, byte_a });
}

TEST_CASE("BWT inversion walks the entire output even on short cycles", "[bwt]")
{
  constexpr byte byte_a{ 'a' };
  constexpr byte byte_b{ 'b' };
  bytes const column{ byte_b, byte_b, byte_b, byte_a, byte_a, byte_a };
  CHECK(impl::inverse(column, 0) == bytes{ byte_a, byte_b, byte_a, byte_b, byte_a, byte_b });
  CHECK(impl::inverse(column, 3) == bytes{ byte_b, byte_a, byte_b, byte_a, byte_b, byte_a });
  CHECK(impl::inverse(column, 5) == impl::inverse(column, 3));
  CHECK(impl::inverse({}, 0).empty());
}

TEST_CASE("BWT rejects an out-of-range primary row", "[bwt]")
{
  auto const invalid = dacoexec::test::error_is(dacoexec::errc::invalid_argument);
  CHECK_THROWS_MATCHES(impl::inverse({}, 1), dacoexec::exception, invalid);
  bytes const input{ byte{}, byte{ 1 } };
  CHECK_THROWS_MATCHES(impl::inverse(input, 2), dacoexec::exception, invalid);
  CHECK_THROWS_MATCHES(impl::inverse(input, std::numeric_limits<std::uint32_t>::max()), dacoexec::exception, invalid);
}
