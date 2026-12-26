#include "../support/encode_cases.hpp"
#include "../support/lz_cases.hpp"
#include <cstddef>
#include <dacoexec/lzf.hpp>
#include <exception>
#include <iostream>
#include <random>
#include <vector>

extern "C" {
#include <lzf.h>
}

namespace {
using bytes = std::vector<std::byte>;

auto cross_decode(bytes const &plain) -> bool
{
  auto const length = static_cast<unsigned>(plain.size());
  auto const encoded = dacoexec::test::encode_bytes<dacoexec::lzf::encode_options>(plain);
  bytes restored(length);
  if (lzf_decompress(encoded.data(), static_cast<unsigned>(encoded.size()), restored.data(), length) != length
      || restored != plain) {
    return false;
  }
  // liblzf initializes its rolling hash with two bytes even on singleton inputs.
  auto padded = plain;
  padded.emplace_back();
  constexpr auto slack = 16;
  bytes wire((2 * plain.size()) + slack);
  auto const count = lzf_compress(padded.data(), length, wire.data(), static_cast<unsigned>(wire.size()));
  if (count == 0) { return false; }
  wire.resize(count);
  return dacoexec::test::valid_lz<dacoexec::lzf::decoder>(wire, { .expected_size_ = length }) == plain;
}
}// namespace

auto main() -> int
try {
  std::mt19937 generator;
  constexpr auto alphabet = 256U;
  constexpr auto longest = 264U;
  for (auto length : { 1U, 2U, 3U, 4U, 8U, 9U, 31U, 32U, 33U, 263U, 264U, 265U, 8192U, 65536U }) {
    bytes plain(length);
    if (!cross_decode(plain)) { return 1; }
    for (std::size_t i = 0; i < plain.size(); ++i) { plain.at(i) = static_cast<std::byte>(i % alphabet); }
    if (!cross_decode(plain)) { return 1; }
    for (auto &value : plain) { value = static_cast<std::byte>(generator() % alphabet); }
    if (!cross_decode(plain)) { return 1; }
  }
  constexpr std::size_t window = 8192;
  bytes far(window, std::byte{ 1 });
  far.front() = std::byte{};
  far.emplace_back();
  far.insert(far.end(), longest - 1, std::byte{ 1 });
  return cross_decode(far) ? 0 : 1;
} catch (std::exception const &error) {
  std::cerr << error.what() << '\n';
  return 1;
}
