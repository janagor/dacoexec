#include "support/encode_cases.hpp"
#include "support/lz4_linked.hpp"
#include "support/lz_cases.hpp"
#include "support/lz_contract.hpp"
#include "support/lz_schedules.hpp"
#include "support/lz_writer.hpp"
#include <algorithm>
#include <catch2/catch_test_macros.hpp>
#include <cstddef>
#include <dacoexec/detail/lz4/encode.hpp>
#include <dacoexec/detail/lz4/input_block.hpp>
#include <dacoexec/error.hpp>
#include <dacoexec/lz4.hpp>
#include <dacoexec/result.hpp>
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
namespace raw = dacoexec::detail::lz4;
using bytes = std::vector<std::byte>;
using dacoexec::errc;
constexpr std::byte letter{ 'A' };
constexpr std::byte zero{};
constexpr std::byte one{ 1 };
constexpr std::byte full{ 0xff };
constexpr std::byte tail{ 0x50 };

auto decoded(bytes const &wire, std::size_t count, std::span<std::byte const> history = {}) -> bytes
{
  return dacoexec::test::valid_lz<dacoexec::test::linked_decoder>(
    wire, { .max_output_bytes_ = count, .history_ = history });
}

auto rejected(bytes const &wire, std::size_t count, std::span<std::byte const> history = {}) -> errc
{
  return dacoexec::test::lz_error<dacoexec::test::linked_decoder>(
    wire, { .max_output_bytes_ = count, .history_ = history });
}
}// namespace

// Literal wire examples and boundary values.
// NOLINTBEGIN(cppcoreguidelines-avoid-magic-numbers,readability-magic-numbers)
TEST_CASE("LZ4 matches can cross a preceding dictionary and overlap their own output", "[lz4]")
{
  bytes const run{ std::byte{ 3 }, one, zero, tail, letter, letter, letter, letter, letter };
  CHECK(decoded(run, 12, bytes{ letter }) == bytes(12, letter));
  CHECK(rejected(run, 12) == errc::invalid_payload);
  bytes dictionary(65536, letter);
  dictionary.front() = zero;
  bytes const far{ std::byte{ 3 }, full, full, tail, letter, letter, letter, letter, letter };
  CHECK(decoded(far, 12, dictionary) == bytes(12, letter));
  CHECK(rejected(far, 12, std::span(dictionary).first(65534)) == errc::invalid_payload);
  dictionary = { one, zero };
  bytes const pair{ std::byte{ 3 }, std::byte{ 2 }, zero, tail, letter, letter, letter, letter, letter };
  CHECK(decoded(pair, 12, dictionary)
        == bytes{ one, zero, one, zero, one, zero, one, letter, letter, letter, letter, letter });
}

TEST_CASE("LZ4 rejects short fields, bad distances and invalid literal tails", "[lz4]")
{
  auto const reject = [](bytes const &body, errc code) -> void { CHECK(rejected(body, 1024) == code); };
  reject({}, errc::truncated_input);
  reject({ std::byte{ 0xf0 }, full }, errc::truncated_input);
  reject({ tail, letter }, errc::truncated_input);
  reject({ std::byte{ 0x10 }, letter, one }, errc::truncated_input);
  reject({ std::byte{ 0x1f }, letter, one, zero, full }, errc::truncated_input);
  reject({ std::byte{ 0x13 }, letter, one, zero }, errc::truncated_input);
  reject({ zero, one, zero }, errc::invalid_payload);
  reject({ std::byte{ 0x10 }, letter, zero, zero }, errc::invalid_payload);
  reject({ std::byte{ 0x12 }, letter, one, zero, tail, letter, letter, letter, letter, letter }, errc::invalid_payload);
  reject(
    { std::byte{ 0x14 }, letter, one, zero, std::byte{ 0x40 }, letter, letter, letter, letter }, errc::invalid_payload);
  CHECK(decoded(bytes{ zero }, 0).empty());
  bytes const run{ std::byte{ 0x1f }, letter, one, zero, full, zero, tail, letter, letter, letter, letter, letter };
  CHECK(decoded(run, 280) == bytes(280, letter));
  for (auto limit : { 0U, 1U, 4U, 19U, 274U, 279U }) { CHECK(rejected(run, limit) == errc::output_limit_exceeded); }
}

TEST_CASE("LZ4 emits exact literal and match extensions, including terminal zero", "[lz4]")
{
  std::mt19937 engine;
  bytes noise(526);
  for (auto &value : noise) { value = static_cast<std::byte>(engine() % 256); }
  auto const exact = [](bytes const &plain, bytes const &wire) -> void {
    CHECK(dacoexec::test::encode_bytes<dacoexec::lz4::block_encode_options>(plain) == wire);
    bytes candidate(1, full);
    REQUIRE(raw::pack(plain, candidate).has_value());
    CHECK(candidate == wire);
    CHECK(decoded(wire, plain.size()) == plain);
  };
  for (auto size :
    { 0U, 1U, 4U, 5U, 11U, 12U, 13U, 14U, 15U, 16U, 254U, 255U, 256U, 269U, 270U, 271U, 524U, 525U, 526U }) {
    bytes const plain(noise.begin(), noise.begin() + size);
    bytes wire{ static_cast<std::byte>(std::min(size, 15U) << 4U) };
    if (size >= 15) {
      wire.insert(wire.end(), (size - 15) / 255, full);
      wire.push_back(static_cast<std::byte>((size - 15) % 255));
    }
    wire.insert(wire.end(), plain.begin(), plain.end());
    exact(plain, wire);
  }
  for (unsigned size = 1; size <= 12; ++size) {
    bytes wire{ static_cast<std::byte>(size << 4U) };
    wire.insert(wire.end(), size, letter);
    exact(bytes(size, letter), wire);
  }
  for (auto size : { 7U, 18U, 19U, 20U, 254U, 255U, 256U, 273U, 274U, 275U, 528U, 529U, 530U }) {
    bytes wire{ static_cast<std::byte>(16 + std::min(size - 4, 15U)), letter, one, zero };
    if (size >= 19) {
      wire.insert(wire.end(), (size - 19) / 255, full);
      wire.push_back(static_cast<std::byte>((size - 19) % 255));
    }
    wire.push_back(tail);
    wire.insert(wire.end(), 5, letter);
    exact(bytes(size + 6, letter), wire);
  }
  bytes short_match(13, letter);
  short_match.at(5) = one;
  exact(short_match,
    { std::byte{ 0x10 },
      letter,
      one,
      zero,
      std::byte{ 0x80 },
      one,
      letter,
      letter,
      letter,
      letter,
      letter,
      letter,
      letter });
}

TEST_CASE("LZ4 can emit the largest offset and never wraps the next one", "[lz4]")
{
  for (auto size : { 65535U, 65536U }) {
    bytes plain(size + 12, zero);
    plain.front() = letter;
    plain.at(size) = letter;
    auto const wire = dacoexec::test::encode_bytes<dacoexec::lz4::block_encode_options>(plain);
    CHECK(decoded(wire, plain.size()) == plain);
    REQUIRE(wire.size() >= 9);
    if (size == 65535) {
      CHECK(wire.at(wire.size() - 9) == std::byte{ 3 });
      CHECK(wire.at(wire.size() - 8) == full);
      CHECK(wire.at(wire.size() - 7) == full);
    }
  }
}

// NOLINTEND(cppcoreguidelines-avoid-magic-numbers,readability-magic-numbers)

TEST_CASE("LZ4 block boundaries and independent limits come from the caller", "[lz4]")
{
  bytes const literals{ tail, letter, letter, letter, letter, letter };
  dacoexec::test::check_raw_block_limit<dacoexec::lz4::block_decoder>(
    literals, dacoexec::field::literal_length, std::span(literals).subspan(1));
  constexpr std::size_t count = 300;
  std::ifstream file(std::filesystem::path(DACOEXEC_FIXTURE_DIR) / "lz4" / "repeat.bin", std::ios::binary);
  REQUIRE(file.is_open());
  std::vector<char> const data{ std::istreambuf_iterator<char>(file), std::istreambuf_iterator<char>() };
  auto const body = std::as_bytes(std::span(data));
  REQUIRE(!body.empty());
  bytes const plain(count, letter);
  CHECK(dacoexec::test::encode_bytes<dacoexec::lz4::block_encode_options>(bytes{}, { .max_input_bytes_ = 0 })
        == bytes{ zero });
  CHECK(dacoexec::test::valid_lz<dacoexec::lz4::block_decoder>(
    bytes{ zero }, { .max_input_bytes_ = 1, .max_output_bytes_ = 0 })
      .empty());
  dacoexec::test::check_lz_writer<dacoexec::lz4::block_encode_options>(
    plain, dacoexec::test::encode_bytes<dacoexec::lz4::block_encode_options>(plain));
  CHECK(dacoexec::test::lz_error<dacoexec::lz4::block_decoder>(body, { .max_input_bytes_ = body.size() - 1 })
        == errc::capacity_exceeded);
  CHECK(dacoexec::test::lz_error<dacoexec::lz4::block_decoder>(body, { .max_output_bytes_ = count - 1 })
        == errc::output_limit_exceeded);
  CHECK(dacoexec::test::valid_lz<dacoexec::lz4::block_decoder>(
          body, { .max_input_bytes_ = body.size(), .max_output_bytes_ = count })
        == plain);
  CHECK(dacoexec::test::valid_lz<dacoexec::lz4::block_decoder>(
          body, { .max_input_bytes_ = body.size() + 1, .max_output_bytes_ = count + 1 })
        == plain);
  CHECK(dacoexec::test::valid_lz<dacoexec::lz4::block_decoder>(
          body, { .max_output_bytes_ = std::numeric_limits<std::size_t>::max() })
        == plain);
  for (std::size_t cut = 0; cut < body.size(); ++cut) {
    // Cutting immediately after the initial literal leaves a complete one-byte block.
    if (cut == 2) {
      CHECK(dacoexec::test::valid_lz<dacoexec::lz4::block_decoder>(body.first(cut)) == bytes{ letter });
    } else {
      CHECK(dacoexec::test::lz_error<dacoexec::lz4::block_decoder>(body.first(cut)) == errc::truncated_input);
    }
  }
}

TEST_CASE("LZ4 public API round trips structured and noisy inputs", "[lz4]")
{
  constexpr std::size_t alphabet_size = 256;
  constexpr std::size_t count = 65537;
  bytes plain(count);
  auto const check = [&]() -> void {
    auto const encoded =
      dacoexec::test::encode_bytes<dacoexec::lz4::block_encode_options>(plain, { .max_input_bytes_ = plain.size() });
    CHECK(dacoexec::test::valid_lz<dacoexec::lz4::block_decoder>(
            encoded, { .max_input_bytes_ = encoded.size(), .max_output_bytes_ = plain.size() })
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
  std::string const text = "A phrase repeats and a phrase repeats.";
  auto const chars = std::as_bytes(std::span(text));
  plain.assign(chars.begin(), chars.end());
  check();
}

TEST_CASE("LZ4 continuation bytes and overlap split independently", "[lz4]")
{
  constexpr std::size_t count = 8193;
  bytes const input(count, letter);
  auto const wire = dacoexec::test::encode_bytes<dacoexec::lz4::block_encode_options>(input);
  bytes scratch(count), plain(count);
  dacoexec::lz4::block_decoder decoder;
  for (std::size_t split = 0; split <= wire.size(); ++split) {
    REQUIRE(decoder.reset({ .max_output_bytes_ = count }, scratch).has_value());
    auto const first = decoder.step(std::span(wire).first(split), false, {}, 256);
    REQUIRE(first.value_if());
    REQUIRE(*first.value_if() == dacoexec::step_status::need_input);
    CHECK(decoder.progress().delivered_bytes_ == 0);
    auto const final = decoder.step(std::span(wire).subspan(split), true, plain, 256);
    REQUIRE(final.value_if());
    REQUIRE(*final.value_if() == dacoexec::step_status::done);
    CHECK(plain == input);
  }
}
