#include "error_test_utils.hpp"
#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers.hpp>
#include <cstddef>
#include <dacoexec/detail/lzf/input_block.hpp>
#include <dacoexec/error.hpp>
#include <dacoexec/lzf.hpp>
#include <filesystem>
#include <fstream>
#include <ios>
#include <iterator>
#include <limits>
#include <random>
#include <span>
#include <string>
#include <vector>

namespace {
namespace lzf = dacoexec::lzf;
using bytes = std::vector<std::byte>;
using dacoexec::errc;
using dacoexec::test::error_is;
constexpr std::byte letter{ 'A' };
constexpr std::byte zero{};
constexpr std::byte full{ 0xff };
constexpr std::byte extended{ 0xe0 };
}// namespace

// Literal wire examples and boundary values.
// NOLINTBEGIN(cppcoreguidelines-avoid-magic-numbers,readability-magic-numbers)
TEST_CASE("LZF control bytes encode literal and match boundaries", "[lzf]")
{
  auto const exact = [](bytes const &plain, bytes const &body) -> void {
    CHECK(lzf::compress(plain) == body);
    CHECK(lzf::decompress(body, plain.size()) == plain);
    for (std::size_t cut = 0; cut < body.size(); ++cut) {
      CHECK_THROWS_AS(lzf::decompress(std::span(body).first(cut), plain.size()), dacoexec::exception);
    }
  };
  exact({}, {});
  exact(bytes(4, letter), { zero, letter, std::byte{ 0x20 }, zero });
  exact(bytes(9, letter), { zero, letter, std::byte{ 0xc0 }, zero });
  exact(bytes(10, letter), { zero, letter, extended, zero, zero });
  exact(bytes(265, letter), { zero, letter, extended, full, zero });
  bytes plain;
  bytes body;
  for (unsigned i = 0; i < 33; ++i) {
    if (i % 32 == 0) { body.push_back(zero); }
    body.at(body.size() - 1 - (i % 32)) = static_cast<std::byte>(i % 32);
    plain.push_back(static_cast<std::byte>(i));
    body.push_back(plain.back());
    exact(plain, body);
  }
}

TEST_CASE("LZF emits maximum distance and puts the extension before the offset", "[lzf]")
{
  constexpr std::size_t window = 8192;
  bytes plain(window, zero);
  plain.front() = letter;
  plain.push_back(letter);
  plain.insert(plain.end(), 9, zero);
  auto const body = lzf::compress(plain);
  REQUIRE(body.size() > 3);
  CHECK(body.at(body.size() - 3) == full);
  CHECK(body.at(body.size() - 2) == std::byte{ 1 });
  CHECK(body.back() == full);
  CHECK(lzf::decompress(body, plain.size()) == plain);
}

TEST_CASE("LZF distinguishes truncation, invalid expansion and limits", "[lzf]")
{
  auto const rejects = [](bytes const &body, std::size_t size, errc code) -> void {
    CHECK_THROWS_MATCHES(lzf::decompress(body, size), dacoexec::exception, error_is(code));
  };
  rejects({ zero }, 1, errc::truncated_input);
  rejects({ extended }, 9, errc::truncated_input);
  rejects({ extended, zero }, 9, errc::truncated_input);
  rejects({ std::byte{ 0x20 }, zero }, 3, errc::invalid_payload);
  rejects({ zero, letter, extended, zero, zero }, 9, errc::invalid_payload);
  rejects({ zero, letter }, 0, errc::invalid_payload);
  rejects({ zero, letter }, 2, errc::invalid_payload);
  rejects({}, 1, errc::invalid_payload);
  bytes const body{ zero, letter };
  CHECK_THROWS_MATCHES(lzf::compress(body, 1), dacoexec::exception, error_is(errc::capacity_exceeded));
  CHECK_THROWS_MATCHES(
    lzf::decompress(body, 1, { .max_input_bytes_ = 1 }), dacoexec::exception, error_is(errc::capacity_exceeded));
  CHECK_THROWS_MATCHES(
    lzf::decompress(body, 1, { .max_output_bytes_ = 0 }), dacoexec::exception, error_is(errc::output_limit_exceeded));
  CHECK(lzf::decompress({}, 0, { .max_input_bytes_ = 0, .max_output_bytes_ = 0 }).empty());
  CHECK(lzf::decompress(body, 1, { .max_input_bytes_ = 2, .max_output_bytes_ = 1 }) == bytes{ letter });
  CHECK(lzf::decompress(body, 1, { .max_input_bytes_ = 3, .max_output_bytes_ = 2 }) == bytes{ letter });
  constexpr auto huge = std::numeric_limits<std::size_t>::max();
  CHECK_THROWS_MATCHES(
    lzf::decompress({}, huge, { .max_output_bytes_ = huge }), dacoexec::exception, error_is(errc::numeric_overflow));
}

// NOLINTEND(cppcoreguidelines-avoid-magic-numbers,readability-magic-numbers)

TEST_CASE("Decode a block produced by liblzf", "[lzf]")
{
  std::ifstream file(std::filesystem::path(DACOEXEC_FIXTURE_DIR) / "lzf" / "repeat.bin", std::ios::binary);
  REQUIRE(file.is_open());
  std::vector<char> const data{ std::istreambuf_iterator<char>(file), std::istreambuf_iterator<char>() };
  auto const body = std::as_bytes(std::span(data));
  constexpr std::size_t count = 300;
  CHECK(lzf::decompress(body, count) == bytes(count, letter));
  for (std::size_t cut = 0; cut < body.size(); ++cut) {
    CHECK_THROWS_AS(lzf::decompress(body.first(cut), count), dacoexec::exception);
  }
}

TEST_CASE("LZF round trips independent block inputs without liblzf", "[lzf]")
{
  constexpr std::size_t alphabet_size = 256;
  constexpr std::size_t count = 8193;
  bytes plain(count);
  auto const check = [&]() -> void {
    auto const encoded = lzf::compress(plain, plain.size());
    CHECK(
      lzf::decompress(encoded, plain.size(), { .max_input_bytes_ = encoded.size(), .max_output_bytes_ = plain.size() })
      == plain);
  };
  for (std::size_t i = 0; i < plain.size(); ++i) { plain.at(i) = static_cast<std::byte>(i % alphabet_size); }
  check();
  std::mt19937 engine;
  for (auto &value : plain) { value = static_cast<std::byte>(engine() % alphabet_size); }
  check();
  for (auto &value : plain) {
    if (value != zero) { value = letter; }
  }
  check();
  std::string const text = "The same phrase. The same phrase.";
  auto const chars = std::as_bytes(std::span(text));
  plain.assign(chars.begin(), chars.end());
  check();
}

TEST_CASE("LZF incremental controls agree across every split", "[lzf]")
{
  using dacoexec::detail::lzf::input_decoder;
  using dacoexec::detail::lzf::longest;
  bytes const wire{ zero, letter, extended, full, zero };
  constexpr std::size_t count = longest + 1;
  bytes scratch(count);
  bytes actual(count);
  for (std::size_t split = 0; split <= wire.size(); ++split) {
    input_decoder decoder;
    REQUIRE(decoder.reset({ .expected_size_ = count }, scratch).has_value());
    auto const first = decoder.step(std::span(wire).first(split), false, {}, 16);
    REQUIRE(first.has_value());
    REQUIRE(*first.value_if() == dacoexec::step_status::need_input);
    REQUIRE(decoder.progress().delivered_bytes_ == 0);
    auto const second = decoder.step(std::span(wire).subspan(split), true, actual, 16);
    REQUIRE(second.has_value());
    REQUIRE(*second.value_if() == dacoexec::step_status::done);
    CHECK(actual == lzf::decompress(wire, count));
  }
}
