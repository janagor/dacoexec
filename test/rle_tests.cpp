#include "error_test_utils.hpp"
#include <catch2/catch_test_macros.hpp>
#include <cstddef>
#include <dacoexec/detail/rle/packets.hpp>
#include <vector>

namespace {
using bytes = std::vector<std::byte>;
using dacoexec::detail::rle::decode_packets;
using dacoexec::detail::rle::encode_packets;
constexpr std::byte a{ 0x41 };
constexpr std::byte b{ 0x42 };

auto check_packets(bytes const &plain, bytes const &packets) -> void
{
  CHECK(encode_packets(plain) == packets);
  CHECK(decode_packets(packets, plain.size()) == plain);
}
}// namespace

TEST_CASE("RLE greedily splits repeats at 130 and reconsiders the tail", "[rle]")
{
  check_packets({}, {});
  check_packets({ a }, { std::byte{ 0 }, a });
  check_packets({ a, a }, { std::byte{ 1 }, a, a });
  check_packets({ a, a, a }, { std::byte{ 128 }, a });
  check_packets({ a, a, a, a }, { std::byte{ 129 }, a });
  for (auto length : { 127U, 128U, 129U, 130U }) {
    check_packets(bytes(length, a), { static_cast<std::byte>(length + 125), a });
  }
  constexpr std::byte full{ 255 };
  check_packets(bytes(131, a), { full, a, std::byte{ 0 }, a });
  check_packets(bytes(260, a), { full, a, full, a });
  check_packets(bytes(261, a), { full, a, full, a, std::byte{ 0 }, a });
  check_packets(bytes(262, a), { full, a, full, a, std::byte{ 1 }, a, a });
  check_packets(
    { b, a, a, a, b, b, b, a }, { std::byte{ 0 }, b, std::byte{ 128 }, a, std::byte{ 128 }, b, std::byte{ 0 }, a });
}

TEST_CASE("RLE literals stop before a run or at 128 bytes", "[rle]")
{
  bytes plain;
  for (std::size_t index = 0; index < 128; ++index) { plain.push_back(static_cast<std::byte>(index)); }
  bytes packets{ std::byte{ 127 } };
  packets.insert(packets.end(), plain.begin(), plain.end());
  check_packets(plain, packets);
  plain.push_back(a);
  packets.insert(packets.end(), { std::byte{ 0 }, a });
  check_packets(plain, packets);
  plain.insert(plain.end(), 3, b);
  packets.insert(packets.end(), { std::byte{ 128 }, b });
  check_packets(plain, packets);
}

TEST_CASE("RLE rejects incomplete, extra and overlong packets", "[rle]")
{
  auto const rejects = [](bytes const &packets, std::size_t size) -> void {
    CHECK_THROWS_MATCHES(
      decode_packets(packets, size), dacoexec::exception, dacoexec::test::error_is(dacoexec::errc::invalid_payload));
  };
  rejects({ std::byte{ 128 } }, 3);
  rejects({ std::byte{ 1 }, a }, 2);
  rejects({ std::byte{ 0 }, a, std::byte{ 0 }, b }, 1);
  rejects({ std::byte{ 128 }, a }, 2);
  rejects({ std::byte{ 1 }, a, b }, 1);
  rejects({ std::byte{ 0 }, a }, 2);
}
