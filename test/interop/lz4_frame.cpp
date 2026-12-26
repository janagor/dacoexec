#include "../support/encode_cases.hpp"
#include "../support/lz_cases.hpp"
#include <algorithm>
#include <cstddef>
#include <dacoexec/detail/lz4/input_descriptor.hpp>
#include <dacoexec/lz4.hpp>
#include <exception>
#include <iostream>
#include <lz4frame.h>
#include <random>
#include <span>
#include <vector>

namespace {
using bytes = std::vector<std::byte>;

auto upstream_reads(bytes const &plain, std::size_t maximum) -> bool
{
  auto const frame = dacoexec::test::encode_bytes<dacoexec::lz4::encode_options>(plain, { .block_size_ = maximum });
  bytes decoded(plain.size() + 1);
  auto capacity = decoded.size();
  auto size = frame.size();
  LZ4F_dctx *context = nullptr;
  if (LZ4F_isError(LZ4F_createDecompressionContext(&context, LZ4F_VERSION)) != 0) { return false; }
  auto const status = LZ4F_decompress(context, decoded.data(), &capacity, frame.data(), &size, nullptr);
  auto const released = LZ4F_freeDecompressionContext(context);
  return status == 0 && released == 0 && size == frame.size() && capacity == plain.size()
         && std::ranges::equal(plain, std::span(decoded).first(capacity));
}

// NOLINTBEGIN(cppcoreguidelines-avoid-magic-numbers,readability-magic-numbers) LZ4F wire offsets and flags.
auto upstream_writes(bytes const &plain, LZ4F_blockSizeID_t size_id) -> bool
{
  LZ4F_preferences_t options{};
  auto &info = options.frameInfo;
  info.blockSizeID = size_id;
  info.contentChecksumFlag = LZ4F_contentChecksumEnabled;
  info.blockChecksumFlag = LZ4F_blockChecksumEnabled;
  info.contentSize = plain.size();
  info.blockMode = LZ4F_blockLinked;
  bytes wire(LZ4F_compressFrameBound(plain.size(), &options));
  auto const size = LZ4F_compressFrame(wire.data(), wire.size(), plain.data(), plain.size(), &options);
  if (LZ4F_isError(size) != 0) { return false; }
  wire.resize(size);
  // Require the requested maximum, linked mode, a stored first block and a compressed successor.
  constexpr std::size_t descriptor_end = 15;
  auto const maximum = dacoexec::detail::lz4::maxima.at(static_cast<std::size_t>(size_id) - 4);
  constexpr std::byte stored{ 0x80 };
  if (wire.at(4) != std::byte{ 0x5c } || wire.at(5) != static_cast<std::byte>(static_cast<unsigned>(size_id) << 4U)
      || (wire.at(descriptor_end + 3) & stored) == std::byte{}
      || (wire.at(descriptor_end + maximum + 8 + 3) & stored) != std::byte{}) {
    return false;
  }
  return dacoexec::test::valid_lz<dacoexec::lz4::decoder>(wire, { .max_output_bytes_ = plain.size() }) == plain;
}
}// namespace

auto main() -> int
try {
  std::mt19937 random;
  constexpr std::size_t repeated = 16384;
  for (auto size_id : { LZ4F_max64KB, LZ4F_max256KB, LZ4F_max1MB, LZ4F_max4MB }) {
    auto const maximum = dacoexec::detail::lz4::maxima.at(static_cast<std::size_t>(size_id) - 4);
    bytes plain(maximum + repeated);
    for (auto &byte : plain) { byte = static_cast<std::byte>(random()); }
    std::ranges::copy(std::span(plain).first(maximum).last(repeated), std::span(plain).subspan(maximum).begin());
    if (!upstream_writes(plain, size_id) || !upstream_reads(plain, maximum)) { return 1; }
    std::ranges::fill(plain, std::byte{ 'A' });
    if (!upstream_reads(plain, maximum)) { return 1; }
  }
  return upstream_reads({}, dacoexec::lz4::encode_options{}.block_size_) ? 0 : 1;
} catch (std::exception const &error) {
  std::cerr << error.what() << '\n';
  return 1;
}
// NOLINTEND(cppcoreguidelines-avoid-magic-numbers,readability-magic-numbers)
