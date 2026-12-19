#include "error_test_utils.hpp"
#include <algorithm>
#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers.hpp>
#include <cstddef>
#include <cstdint>
#include <dacoexec/bwt.hpp>
#include <dacoexec/detail/bwt_rle/payload.hpp>
#include <dacoexec/detail/rle/packets.hpp>
#include <dacoexec/detail/support/endian.hpp>
#include <dacoexec/error.hpp>
#include <dacoexec/mtf.hpp>
#include <span>
#include <string_view>
#include <vector>

namespace {
namespace payload = dacoexec::detail::bwt_rle;
using bytes = std::vector<std::byte>;
constexpr std::size_t row_size = sizeof(std::uint32_t);

auto check_stages(std::span<std::byte const> plain) -> void
{
  auto const block = dacoexec::bwt::transform(plain);
  auto const ranks = dacoexec::mtf::encode(block.last_column_);
  auto const body = payload::encode_payload(plain);
  REQUIRE(body.size() > row_size);
  auto const wire = std::span(body);
  CHECK(dacoexec::detail::support::read_u32_le(wire.first<row_size>()) == block.primary_index_);
  auto const packets = wire.subspan(row_size);
  CHECK(std::ranges::equal(packets, dacoexec::detail::rle::encode_packets(ranks)));
  auto const decoded = dacoexec::detail::rle::decode_packets(packets, plain.size());
  CHECK(decoded == ranks);
  CHECK(dacoexec::mtf::decode(decoded) == block.last_column_);
  CHECK(std::ranges::equal(payload::decode_payload(body, plain.size()), plain));
}
}// namespace

TEST_CASE("DBR1 matches standalone BWT, MTF and RLE stages before fallback", "[bwt_rle]")
{
  for (std::string_view const text : { "a", "banana", "bababa", "the quick brown fox" }) {
    check_stages(std::as_bytes(std::span(text)));
  }
  constexpr auto alphabet = 256U;
  bytes descending;
  for (auto i = alphabet; i > 0; --i) { descending.push_back(static_cast<std::byte>(i - 1)); }
  descending.push_back(std::byte{});
  check_stages(descending);
  check_stages(bytes((2 * dacoexec::detail::rle::max_run) + 1));
}

TEST_CASE("DBR1 rejects invalid primary rows and incomplete or excessive rank expansions", "[bwt_rle]")
{
  constexpr std::size_t size = 6;
  constexpr auto run = 0x83U;
  auto const reject = [](bytes const &body) -> void {
    CHECK_THROWS_MATCHES(payload::decode_payload(body, size),
      dacoexec::exception,
      dacoexec::test::error_is(dacoexec::errc::invalid_payload));
  };
  for (std::size_t length = 0; length <= row_size; ++length) { reject(bytes(length)); }
  bytes body(row_size);
  body.push_back(std::byte{ run });
  reject(body);
  body.push_back(std::byte{});
  CHECK(payload::decode_payload(body, size) == bytes(size));
  body.front() = std::byte{ size };
  reject(body);
  body.front() = std::byte{};
  body.at(row_size) = std::byte{ run - 1 };
  reject(body);
  body.at(row_size) = std::byte{ run + 1 };
  reject(body);
  body.at(row_size) = std::byte{ run };
  body.insert(body.end(), { std::byte{}, std::byte{} });
  reject(body);
}
