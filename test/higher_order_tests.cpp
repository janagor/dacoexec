#include "error_test_utils.hpp"
#include <array>
#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers.hpp>
#include <cstddef>
#include <cstdint>
#include <dacoexec/detail/arithmetic/range/model_payload.hpp>
#include <dacoexec/detail/context_range/model.hpp>
#include <dacoexec/error.hpp>
#include <map>
#include <span>
#include <vector>

namespace {
namespace engine = dacoexec::detail::arithmetic;
namespace context = dacoexec::detail::context_range;
using symbol = std::uint8_t;
using history = std::vector<symbol>;

struct interval
{
  std::uint32_t low_;
  std::uint32_t weight_;
  std::uint32_t total_;
  auto operator==(interval const &) const -> bool = default;
};

struct trace
{
  std::vector<interval> parts_;
  std::size_t cursor_ = 0;

  void encode(std::uint32_t low, std::uint32_t weight, std::uint32_t total)
  { parts_.push_back({ low, weight, total }); }

  auto cumulative(std::uint32_t total) const -> std::uint32_t
  {
    auto const &part = parts_.at(cursor_);
    REQUIRE(part.total_ == total);
    return part.low_ + part.weight_ - 1;
  }

  void decode(std::uint32_t low, std::uint32_t weight, std::uint32_t total)
  { REQUIRE(parts_.at(cursor_++) == interval{ low, weight, total }); }
};

template<class Model> void check_trace(history const &input, trace const &expected)
{
  trace encoded;
  Model encoder;
  for (auto value : input) { encoder.encode(value, encoded); }
  REQUIRE(encoded.parts_ == expected.parts_);
  Model decoder;
  auto source = expected;
  for (auto value : input) { REQUIRE(decoder.decode(source) == value); }
  CHECK(source.cursor_ == source.parts_.size());

  auto const plain = std::as_bytes(std::span(input));
  auto payload = engine::encode_model<Model>(plain);
  auto const decode = [&]() { return engine::decode_model<Model>(payload, input.size()); };
  REQUIRE(decode() == std::vector<std::byte>(plain.begin(), plain.end()));
  payload.push_back(std::byte{});
  CHECK_THROWS_MATCHES(decode(), dacoexec::exception, dacoexec::test::error_is(dacoexec::errc::invalid_payload));
  payload.resize(payload.size() - 2);
  CHECK_THROWS_MATCHES(decode(), dacoexec::exception, dacoexec::test::error_is(dacoexec::errc::invalid_payload));
}

auto range_reference(history const &input, std::size_t order) -> trace
{
  std::map<history, std::map<symbol, unsigned>> extra;
  history key;
  trace result;
  for (auto value : input) {
    auto &counts = extra[key];
    std::uint32_t low = value;
    std::uint32_t total = 256;
    for (auto const &[byte, count] : counts) {
      if (byte < value) { low += count; }
      total += count;
    }
    result.encode(low, 1 + counts[value], total);
    ++counts[value];
    if (total == 32768) {
      for (auto &entry : counts) { entry.second /= 2; }
    }
    key.push_back(value);
    if (key.size() > order) { key.erase(key.begin()); }
  }
  return result;
}
}// namespace

TEST_CASE("DCR1 matches independent context intervals at startup and rescaling", "[models]")
{
  history input{ 0, 1, 2, 1, 0, 1, 2, 2, 1, 2, 0, 255 };
  for (unsigned i = 0; i < 33000; ++i) { input.push_back(3); }
  for (unsigned i = 0; i < 256; ++i) { input.push_back(static_cast<symbol>(i)); }
  check_trace<context::probabilities<1>>(input, range_reference(input, 1));
  check_trace<context::probabilities<2>>(input, range_reference(input, 2));
}
