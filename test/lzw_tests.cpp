#include <algorithm>
#include <catch2/catch_test_macros.hpp>
#include <cstddef>
#include <cstdint>
#include <dacoexec/detail/lzw/dictionary.hpp>
#include <map>
#include <random>
#include <string>
#include <vector>

namespace {
namespace payload = dacoexec::detail::lzw;
using bytes = std::vector<std::byte>;
using codes = std::vector<std::uint16_t>;
constexpr std::byte byte_a{ 'A' };
constexpr std::byte byte_b{ 'B' };
constexpr std::uint16_t code_a = 'A';
constexpr std::uint16_t code_b = 'B';
constexpr std::uint16_t first_index = 256;
constexpr std::uint16_t last_index = 4095;

auto trace(bytes const &plain) -> codes
{
  codes result;
  payload::parse(plain, [&](std::uint16_t code) -> void { result.push_back(code); });
  return result;
}

// Independent oracle storing the complete phrase strings, including literals.
auto reference_codes(bytes const &plain) -> codes
{
  std::map<std::string, std::uint16_t> phrases;
  for (std::uint16_t value = 0; value < first_index; ++value) {
    phrases.emplace(std::string(1, static_cast<char>(value)), value);
  }
  codes result;
  std::string prefix;
  for (auto value : plain) {
    auto const suffix = std::to_integer<char>(value);
    auto const candidate = prefix + suffix;
    if (phrases.contains(candidate)) {
      prefix = candidate;
    } else {
      result.push_back(phrases.at(prefix));
      if (phrases.size() <= last_index) { phrases.emplace(candidate, static_cast<std::uint16_t>(phrases.size())); }
      prefix = suffix;
    }
  }
  if (!prefix.empty()) { result.push_back(phrases.at(prefix)); }
  return result;
}

auto saturation_input() -> bytes
{
  constexpr std::size_t size = 32768;
  bytes plain(size);
  std::minstd_rand next;
  std::ranges::generate(plain, [&]() -> std::byte { return static_cast<std::byte>(next()); });
  return plain;
}
}// namespace

TEST_CASE("LZW emits the longest known phrase and restarts each parse with literals", "[lzw]")
{
  CHECK(trace({}).empty());
  CHECK(trace({ byte_a }) == codes{ code_a });
  CHECK(trace({ byte_a, byte_a, byte_a }) == codes{ code_a, first_index });
  CHECK(trace({ byte_a, byte_b, byte_a, byte_b, byte_a, byte_b, byte_a })
        == codes{ code_a, code_b, first_index, first_index + 2 });
  CHECK(trace({ byte_a, byte_b }) == codes{ code_a, code_b });
}

TEST_CASE("LZW matches a string dictionary long after saturation", "[lzw]")
{
  auto const plain = saturation_input();
  auto const expected = reference_codes(plain);
  REQUIRE(expected.size() > last_index);
  CHECK(trace(plain) == expected);
}
