#include <catch2/catch_test_macros.hpp>
#include <cstddef>
#include <dacoexec/detail/lz77/matcher.hpp>
#include <random>
#include <span>
#include <vector>

namespace {
using bytes = std::vector<std::byte>;
using dacoexec::detail::lz77::token;
using tokens = std::vector<token>;
constexpr std::byte byte_a{ 'A' };
constexpr std::byte byte_b{ 'B' };
constexpr std::size_t window = 32768;
constexpr std::size_t longest = 258;
constexpr std::size_t budget = 64;

auto parse(bytes const &plain, bytes const &history = {}) -> tokens
{
  tokens result;
  dacoexec::detail::lz77::matcher(plain, history).parse([&](token const &next) -> void { result.push_back(next); });
  return result;
}

// Scan every distance, counting only candidates with a full three-byte prefix.
auto exhaustive(bytes const &plain, bytes history) -> tokens
{
  auto position = history.size();
  history.insert(history.end(), plain.begin(), plain.end());
  tokens result;
  while (position < history.size()) {
    token best{ .literal_ = history.at(position) };
    std::size_t candidates = 0;
    for (std::size_t distance = 1; distance <= position && distance <= window && candidates < budget; ++distance) {
      std::size_t length = 0;
      while (length < longest && length < history.size() - position
             && history.at(position + length) == history.at(position + length - distance)) {
        ++length;
      }
      if (length >= 3) {
        ++candidates;
        if (length > best.length_) { best = { .length_ = length, .distance_ = distance }; }
      }
    }
    result.push_back(best);
    position += best.length_;
  }
  return result;
}
}// namespace

TEST_CASE("LZ77 greedy parses agree with exhaustive search including skipped positions", "[lz77]")
{
  std::mt19937 random;
  constexpr std::size_t trials = 128;
  for (std::size_t trial = 0; trial < trials; ++trial) {
    auto const generate = [&](std::size_t size) -> bytes {
      bytes result(size);
      for (auto &value : result) { value = static_cast<std::byte>(random() % (1 + (trial % 4))); }
      return result;
    };
    auto const history = generate(trial / 2);
    auto const plain = generate(trial);
    CHECK(parse(plain, history) == exhaustive(plain, history));
  }
}

TEST_CASE("LZ77 retains the nearest eligible prefix and supports overlap across blocks", "[lz77]")
{
  CHECK(parse(bytes(longest + 1, byte_a)) == tokens{ { .literal_ = byte_a }, { .length_ = longest, .distance_ = 1 } });
  CHECK(parse(bytes(longest, byte_a), { byte_a }) == tokens{ { .length_ = longest, .distance_ = 1 } });
  bytes history(window, byte_b);
  history.front() = byte_a;
  bytes const target{ byte_a, byte_b, byte_b };
  CHECK(parse(target, history) == tokens{ { .length_ = 3, .distance_ = window } });
  history.push_back(byte_b);
  CHECK(parse(target, history) == exhaustive(target, history));
  history.front() = byte_b;
  history.at(1) = byte_a;
  CHECK(parse(target, history) == tokens{ { .length_ = 3, .distance_ = window } });
}

TEST_CASE("LZ77 searches exactly the newest 64 matching prefixes", "[lz77]")
{
  bytes const target{ byte_a, byte_a, byte_a, byte_b };
  auto history = target;
  for (std::size_t count = 1; count < budget; ++count) {
    history.insert(history.end(), { byte_a, byte_a, byte_a, std::byte{} });
  }
  CHECK(parse(target, history) == tokens{ { .length_ = target.size(), .distance_ = history.size() } });
  history.insert(history.end(), { byte_a, byte_a, byte_a, std::byte{} });
  CHECK(parse(target, history) == tokens{ { .length_ = 3, .distance_ = 4 }, { .literal_ = byte_b } });
}
