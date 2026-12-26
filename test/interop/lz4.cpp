#include "../support/encode_cases.hpp"
#include "../support/lz4_linked.hpp"
#include "../support/lz_cases.hpp"
#include <algorithm>
#include <cstddef>
#include <dacoexec/lz4.hpp>
#include <exception>
#include <iostream>
#include <lz4.h>
#include <random>
#include <span>
#include <vector>

namespace {
using bytes = std::vector<char>;
constexpr auto alphabet = 256U;
constexpr int window = 65535;

auto cross_decode(bytes const &plain) -> bool
{
  auto const input = std::as_bytes(std::span(plain));
  auto const encoded = dacoexec::test::encode_bytes<dacoexec::lz4::block_encode_options>(input);
  bytes wire(encoded.size());
  std::ranges::copy(encoded, std::as_writable_bytes(std::span(wire)).begin());
  auto const length = static_cast<int>(plain.size());
  bytes restored(plain.size() + 1);
  if (LZ4_decompress_safe(wire.data(), restored.data(), static_cast<int>(wire.size()), length) != length
      || !std::ranges::equal(plain, std::span(restored).first(plain.size()))) {
    return false;
  }
  auto const bound = LZ4_compressBound(length);
  wire.resize(static_cast<std::size_t>(bound));
  auto const count = LZ4_compress_default(plain.empty() ? "" : plain.data(), wire.data(), length, bound);
  if (count <= 0) { return false; }
  auto const block = std::as_bytes(std::span(wire).first(static_cast<std::size_t>(count)));
  return std::ranges::equal(
    dacoexec::test::valid_lz<dacoexec::lz4::block_decoder>(block, { .max_output_bytes_ = plain.size() }), input);
}

auto linked_decode(std::mt19937 &engine) -> bool
{
  bytes history(window);
  for (auto &value : history) { value = static_cast<char>(engine() % alphabet); }
  constexpr int length = 4096;
  bytes const plain(history.end() - length, history.end());
  LZ4_stream_t stream{};
  if (LZ4_loadDict(&stream, history.data(), window) != window) { return false; }
  auto const bound = LZ4_compressBound(length);
  bytes wire(static_cast<std::size_t>(bound));
  auto const count = LZ4_compress_fast_continue(&stream, plain.data(), wire.data(), length, bound, 1);
  if (count <= 0 || count >= length) { return false; }
  bytes restored(length);
  if (LZ4_decompress_safe(wire.data(), restored.data(), count, length) >= 0
      || LZ4_decompress_safe_usingDict(wire.data(), restored.data(), count, length, history.data(), window) != length
      || restored != plain) {
    return false;
  }
  auto const block = std::as_bytes(std::span(wire).first(static_cast<std::size_t>(count)));
  return std::ranges::equal(dacoexec::test::valid_lz<dacoexec::test::linked_decoder>(
                              block, { .max_output_bytes_ = length, .history_ = std::as_bytes(std::span(history)) }),
    std::as_bytes(std::span(plain)));
}
}// namespace

auto main() -> int
try {
  std::mt19937 engine;
  for (auto size : { 0U,
         1U,
         4U,
         5U,
         11U,
         12U,
         13U,
         14U,
         15U,
         16U,
         24U,
         25U,
         26U,
         269U,
         270U,
         271U,
         279U,
         280U,
         281U,
         535U,
         65535U,
         65536U }) {
    bytes plain(size);
    if (!cross_decode(plain)) { return 1; }
    for (std::size_t i = 0; i < plain.size(); ++i) { plain.at(i) = static_cast<char>(i % alphabet); }
    if (!cross_decode(plain)) { return 1; }
    for (auto &value : plain) { value = static_cast<char>(engine() % alphabet); }
    if (!cross_decode(plain)) { return 1; }
  }
  constexpr auto margin = 12;
  bytes far(window + margin);
  far.front() = 'A';
  far.at(window) = 'A';
  return cross_decode(far) && linked_decode(engine) ? 0 : 1;
} catch (std::exception const &error) {
  std::cerr << error.what() << '\n';
  return 1;
}
