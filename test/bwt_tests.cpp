#include "error_test_utils.hpp"
#include <algorithm>
#include <catch2/catch_message.hpp>
#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers.hpp>
#include <cstddef>
#include <cstdint>
#include <dacoexec/bwt.hpp>
#include <dacoexec/detail/bwt/inverse.hpp>
#include <dacoexec/detail/bwt/transform.hpp>
#include <dacoexec/error.hpp>
#include <dacoexec/result.hpp>
#include <limits>
#include <span>
#include <utility>
#include <vector>

namespace {
namespace impl = dacoexec::detail::bwt;
using std::byte;
using bytes = std::vector<byte>;

auto restored(bytes const &column, std::uint32_t row) -> bytes
{
  bytes output(column.size());
  bytes storage(dacoexec::bwt::workspace_size(column.size()));
  REQUIRE(dacoexec::bwt::inverse(column, row, output, storage).has_value());
  return output;
}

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
  bytes column(input.size());
  auto const row = impl::write_column(input, column);
  REQUIRE(row.value_if());
  REQUIRE(*row.value_if() == primary);
  REQUIRE(column == last);
  auto const result = dacoexec::bwt::transform(input);
  REQUIRE(result.last_column_ == last);
  REQUIRE(result.primary_index_ == primary);
  bytes output(input.size());
  bytes storage(dacoexec::bwt::workspace_size(input.size()) + 1, byte{ 1 });
  REQUIRE(dacoexec::bwt::inverse(last, primary, output, std::span(storage).subspan(1)).has_value());
  REQUIRE(output == input);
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
  auto const result = dacoexec::bwt::transform(bytes{ byte_b, byte_a, byte_n, byte_a, byte_n, byte_a });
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
  CHECK(restored(column, 0) == bytes{ byte_a, byte_b, byte_a, byte_b, byte_a, byte_b });
  CHECK(restored(column, 3) == bytes{ byte_b, byte_a, byte_b, byte_a, byte_b, byte_a });
  CHECK(restored(column, 5) == restored(column, 3));
  CHECK(restored({}, 0).empty());
}

TEST_CASE("BWT rejects an out-of-range primary row", "[bwt]")
{
  auto const invalid = [](bytes const &column, std::uint32_t row) -> void {
    auto const status = dacoexec::bwt::inverse(column, row, {}, {});
    REQUIRE(status.error_if());
    CHECK(*status.error_if() == dacoexec::failure{ dacoexec::errc::invalid_argument, dacoexec::field::primary_row });
  };
  invalid({}, 1);
  bytes const input{ byte{}, byte{ 1 } };
  invalid(input, 2);
  invalid(input, std::numeric_limits<std::uint32_t>::max());
}

TEST_CASE("BWT accepts 16 MiB and rejects one byte more in either direction", "[bwt]")
{
  constexpr std::size_t limit = std::size_t{ 16 } * 1024U * 1024U;
  bytes input(limit);
  for (std::size_t i = 0; i < limit; i += 2) { input.at(i) = byte{ 1 }; }
  auto const result = dacoexec::bwt::transform(input);
  CHECK(result.primary_index_ == limit / 2);
  CHECK(result.last_column_.size() == limit);
  CHECK(restored(result.last_column_, result.primary_index_) == input);

  input.push_back(byte{});
  auto const invalid = dacoexec::test::error_is(dacoexec::errc::invalid_argument);
  CHECK_THROWS_MATCHES(dacoexec::bwt::transform(input), dacoexec::exception, invalid);
  auto const status = dacoexec::bwt::inverse(input, 0, {}, {});
  REQUIRE(status.error_if());
  CHECK(status.error_if()->code_ == dacoexec::errc::invalid_argument);
}

TEST_CASE("BWT inversion validates both capacities before publishing", "[bwt]")
{
  using dacoexec::errc;
  using dacoexec::failure;
  using dacoexec::field;
  bytes const column{ byte{ 1 }, byte{} };
  bytes output(3, byte{ 2 });
  bytes storage(dacoexec::bwt::workspace_size(column.size()));
  auto const short_output = dacoexec::bwt::inverse(column, 0, std::span(output).first(1), storage);
  REQUIRE(short_output.error_if());
  CHECK(*short_output.error_if() == failure{ errc::capacity_exceeded, field::output });
  auto const short_storage = dacoexec::bwt::inverse(column, 0, output, std::span(storage).subspan(1));
  REQUIRE(short_storage.error_if());
  CHECK(*short_storage.error_if() == failure{ errc::capacity_exceeded, field::workspace });
  CHECK(output == bytes(3, byte{ 2 }));
  REQUIRE(dacoexec::bwt::inverse(column, 0, output, storage).has_value());
  CHECK(output == bytes{ byte{}, byte{ 1 }, byte{ 2 } });
  CHECK(dacoexec::bwt::workspace_size(impl::block_limit + 1) == 0);
}

TEST_CASE("BWT forward checks capacity before writing the last column", "[bwt]")
{
  bytes const input{ byte{ 1 }, byte{} };
  bytes output(3, byte{ 2 });
  auto const short_column = impl::write_column(input, std::span(output).first(1));
  REQUIRE(short_column.error_if());
  CHECK(*short_column.error_if() == dacoexec::failure{ dacoexec::errc::capacity_exceeded, dacoexec::field::output });
  CHECK(output == bytes(3, byte{ 2 }));
  auto const row = impl::write_column(input, output);
  REQUIRE(row.value_if());
  CHECK(*row.value_if() == 1);
  CHECK(output == bytes{ byte{ 1 }, byte{}, byte{ 2 } });
}
