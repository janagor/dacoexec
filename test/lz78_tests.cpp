#include <catch2/catch_test_macros.hpp>
#include <cstddef>
#include <cstdint>
#include <dacoexec/detail/lz78/dictionary.hpp>
#include <utility>
#include <vector>

namespace {
namespace payload = dacoexec::detail::lz78;
using bytes = std::vector<std::byte>;
using pairs = std::vector<std::pair<std::uint16_t, std::byte>>;
constexpr std::byte byte_a{ 'A' };
constexpr std::byte byte_b{ 'B' };
}// namespace

TEST_CASE("LZ78 greedily extends the longest prefix and leaves a known tail", "[lz78]")
{
  pairs trace;
  auto const emit = [&](std::uint16_t prefix, std::byte suffix) -> void { trace.emplace_back(prefix, suffix); };
  CHECK(payload::parse({}, emit) == 0);
  CHECK(trace.empty());
  CHECK(payload::parse(bytes{ byte_a, byte_b, byte_a }, emit) == 1);
  CHECK(trace == pairs{ { 0, byte_a }, { 0, byte_b } });
  trace.clear();
  // A | AB | ABA | AB
  CHECK(payload::parse(bytes{ byte_a, byte_a, byte_b, byte_a, byte_b, byte_a, byte_a, byte_b }, emit) == 2);
  CHECK(trace == pairs{ { 0, byte_a }, { 1, byte_b }, { 2, byte_a } });
  trace.clear();
  CHECK(payload::parse(bytes{ byte_a, byte_a, byte_b }, emit) == 0);
  CHECK(trace == pairs{ { 0, byte_a }, { 1, byte_b } });
}

TEST_CASE("LZ78 resets immediately on insertion 65535 and reassigns index one", "[lz78]")
{
  payload::dictionary phrases;
  for (std::uint16_t parent = 0; parent < payload::last_index - 1; ++parent) {
    if (phrases.extend(parent, byte_a) != 0) { FAIL("Unexpected existing phrase"); }
  }
  CHECK(phrases.extend(0, byte_a) == 1);
  CHECK(phrases.extend(payload::last_index - 2, byte_a) == payload::last_index - 1);
  CHECK(phrases.extend(payload::last_index - 1, byte_a) == 0);
  CHECK(phrases.empty());
  CHECK(phrases.extend(0, byte_a) == 0);
  CHECK(phrases.extend(0, byte_a) == 1);
}
