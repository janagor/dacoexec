#include "error_test_utils.hpp"
#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers.hpp>
#include <cstddef>
#include <dacoexec/detail/lzss/tokens.hpp>
#include <dacoexec/error.hpp>
#include <vector>

namespace {
using bytes = std::vector<std::byte>;
using dacoexec::detail::lzss::encode_tokens;
using dacoexec::detail::lzss::decode_tokens;
constexpr std::byte letter{ 'A' };
constexpr std::byte one{ 1 };
constexpr std::byte zero{};
constexpr std::byte full{ 0xff };
}// namespace

// Literal wire examples and boundary values.
// NOLINTBEGIN(cppcoreguidelines-avoid-magic-numbers,readability-magic-numbers)
TEST_CASE("DSS1 flag groups and packed match boundaries", "[lzss]")
{
  auto const exact = [](bytes const &plain, bytes const &body) -> void {
    CHECK(encode_tokens(plain) == body);
    CHECK(decode_tokens(body, plain.size()) == plain);
  };
  exact({}, {});
  exact(bytes(4, letter), { one, letter, zero, zero });
  exact(bytes(19, letter), { one, letter, zero, std::byte{ 0xf0 } });
  bytes plain;
  bytes body{ full };
  for (unsigned i = 0; i < 8; ++i) {
    plain.push_back(static_cast<std::byte>(i));
    body.push_back(plain.back());
  }
  exact(plain, body);
  plain.insert(plain.end(), { zero, one, std::byte{ 2 }, letter });
  body.insert(body.end(), { std::byte{ 2 }, std::byte{ 7 }, zero, letter });
  exact(plain, body);
  constexpr std::size_t window = 4096;
  plain.assign(window, zero);
  plain.front() = letter;
  plain.push_back(letter);
  plain.insert(plain.end(), 17, zero);
  body = encode_tokens(plain);
  REQUIRE(body.size() > 2);
  CHECK(body.at(body.size() - 2) == full);
  CHECK(body.back() == full);
  CHECK(decode_tokens(body, plain.size()) == plain);
}

TEST_CASE("DSS1 rejects truncated and inconsistent token groups", "[lzss]")
{
  auto const rejects = [](bytes const &body, std::size_t size) -> void {
    CHECK_THROWS_MATCHES(
      decode_tokens(body, size), dacoexec::exception, dacoexec::test::error_is(dacoexec::errc::invalid_payload));
  };
  rejects({}, 1);
  rejects({ one }, 1);
  rejects({ zero, zero, zero }, 3);
  rejects({ one, letter, zero }, 4);
  rejects({ one, letter, one, zero }, 4);
  rejects({ one, letter, zero, zero }, 3);
  rejects({ full, letter }, 1);
  rejects({ one, letter, zero }, 1);
}

// NOLINTEND(cppcoreguidelines-avoid-magic-numbers,readability-magic-numbers)
