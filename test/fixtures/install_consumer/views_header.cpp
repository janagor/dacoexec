#include "../encode.hpp"
#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <dacoexec/deflate.hpp>
#include <dacoexec/deflate_decoder.hpp>
#include <dacoexec/views.hpp>
#include <iterator>
#include <ranges>
#include <span>
#include <vector>

[[nodiscard]] auto installed_views_round_trip() -> bool
{
  constexpr std::int64_t negative = -13;
  std::array<std::int64_t, 3> input{ -1, 2, negative };
  auto values = input | dacoexec::views::encode::zigzag() | dacoexec::views::decode::zigzag();
  std::array<char, 5> text{ 'h', 'e', 'l', 'l', 'o' };
  auto const first = std::as_bytes(std::span(text));
  namespace dv = dacoexec::views;
  auto const split = dv::blocks(2);
  if (!split.has_value() || dv::blocks(0).has_value()) { return false; }
  auto joined = text | *split.value_if() | std::views::join;
  if (!std::ranges::equal(joined, first)) { return false; }
  auto encoded = text | dv::bytes() | dv::encode::mtf();
  std::vector<std::byte> wire;
  std::vector<std::byte> ranks;
  std::ranges::copy(encoded, std::back_inserter(ranks));
  if (!encode_fixture(ranks, wire, dacoexec::deflate::encode_options{}).has_value()) { return false; }
  std::array<std::byte, 5> plain{};
  dacoexec::deflate::decoder decoder;
  if (!decoder.reset({ .max_output_bytes_ = plain.size() }).has_value()) { return false; }
  auto const status = decoder.step(wire, true, plain, 256);
  if (!status.has_value() || *status.value_if() != dacoexec::step_status::done) { return false; }
  auto round_trip = plain | dv::decode::mtf();
  return std::ranges::equal(values, input) && first.size() == text.size() && std::ranges::equal(round_trip, first);
}
