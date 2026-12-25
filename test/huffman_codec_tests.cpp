#include "support/archive_cases.hpp"
#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <dacoexec/detail/codec/frame_header.hpp>
#include <dacoexec/detail/codec/native_fields.hpp>
#include <dacoexec/detail/huffman/block.hpp>
#include <dacoexec/detail/huffman/encode_cost.hpp>
#include <dacoexec/detail/huffman/encoded_block.hpp>
#include <dacoexec/detail/huffman/input_frame.hpp>
#include <dacoexec/detail/huffman/tree.hpp>
#include <dacoexec/detail/huffman/types.hpp>
#include <dacoexec/detail/model/frequency.hpp>
#include <dacoexec/detail/support/byte.hpp>
#include <dacoexec/error.hpp>
#include <dacoexec/huffman.hpp>
#include <dacoexec/huffman_decoder.hpp>
#include <utility>
#include <vector>

#include <catch2/catch_test_macros.hpp>

#include <array>
#include <limits>
#include <random>
#include <string_view>

namespace {
using dacoexec::detail::model::alphabet_size;
using dacoexec::detail::huffman::block_encoding;
using dacoexec::detail::huffman::code_length_table;
using dacoexec::detail::huffman::compress_block;
using dacoexec::detail::huffman::encoded_block;
using dacoexec::detail::model::frequency_table;
using dacoexec::detail::huffman::max_canonical_bits;
namespace huffman_detail = dacoexec::detail::huffman;
constexpr std::size_t large_block = 4096;
constexpr std::size_t mebibyte = std::size_t{ 1024 } * 1024U;
constexpr std::uint64_t sequence = 42;
constexpr unsigned random_seed = 12345;
constexpr unsigned high_bit_value = 0x80;
constexpr unsigned all_bits_value = 0xFF;
constexpr unsigned golden_first = 0x05;
constexpr unsigned golden_second = 0x6E;
constexpr std::string_view sample = "AAAAABBCD";

[[nodiscard]] auto golden() -> encoded_block
{
  encoded_block block;
  block.sequence_ = sequence;
  block.encoding_ = block_encoding::canonical_huffman;
  block.uncompressed_size_ = sample.size();
  block.payload_ = { std::byte{ golden_first }, std::byte{ golden_second } };
  block.lengths_.at('A') = 1;
  block.lengths_.at('B') = 2;
  block.lengths_.at('C') = 3;
  block.lengths_.at('D') = 3;
  block.padding_bits_ = 1;
  return block;
}

using dhf_decoder = dacoexec::huffman::decoder;
constexpr std::uint32_t sample_crc = 0x61da4733U;

auto archive(encoded_block const &block, std::uint32_t checksum = sample_crc) -> std::vector<std::byte>
{
  namespace frame = dacoexec::detail::codec;
  std::vector<std::byte> bytes(huffman_detail::signature.begin(), huffman_detail::signature.end());
  auto const header = frame::encode_frame_header(frame::native_header{ frame::native_kind::compressed,
    static_cast<std::uint32_t>(block.uncompressed_size_),
    static_cast<std::uint32_t>(block.payload_.size()),
    checksum });
  bytes.insert(bytes.end(), header.begin(), header.end());
  for (auto width : block.lengths_) { bytes.push_back(static_cast<std::byte>(width)); }
  bytes.insert(bytes.end(), block.payload_.begin(), block.payload_.end());
  auto const end = frame::encode_frame_header(frame::native_header{});
  bytes.insert(bytes.end(), end.begin(), end.end());
  return bytes;
}

auto round_trip(std::vector<std::byte> const &bytes) -> void
{
  auto const cap = std::max(std::size_t{ 1 }, bytes.size());
  auto const wire = dacoexec::huffman::compress(bytes, { .block_size_ = cap });
  CHECK(dacoexec::test::valid_archive<dhf_decoder>(wire, { cap, bytes.size() }) == bytes);
}
}// namespace

TEST_CASE("Block codec round trips boundary sizes and binary input", "[huffman][codec]")
{
  constexpr std::array sizes{ std::size_t{ 0 },
    std::size_t{ 1 },
    std::size_t{ 7 },
    std::size_t{ 8 },
    std::size_t{ 9 },
    alphabet_size - 1U,
    alphabet_size,
    alphabet_size + 1U,
    large_block,
    mebibyte };
  for (auto size : sizes) {
    round_trip(std::vector<std::byte>(size, std::byte{ 'A' }));
    std::vector<std::byte> binary(size);
    for (std::size_t index = 0; index < size; ++index) {
      binary.at(index) = static_cast<std::byte>(index % alphabet_size);
    }
    round_trip(binary);
  }
  round_trip({});
  round_trip({ std::byte{ 0 }, std::byte{ high_bit_value }, std::byte{ all_bits_value } });
  std::vector<std::byte> text;
  for (auto value : sample) { text.push_back(static_cast<std::byte>(value)); }
  round_trip(text);
  round_trip(std::vector<std::byte>{ std::byte{ 'A' }, std::byte{ 'B' } });
}

// Catch assertions expand into branches; keep the related selection checks together.
TEST_CASE("Block selection is conservative and deterministic", "[huffman][codec]")
{
  constexpr auto singleton_savings_bits = dacoexec::detail::support::bits_per_byte - 1U;
  constexpr auto tie_size = alphabet_size + (alphabet_size / singleton_savings_bits) + 1U;
  auto tie = compress_block({ sequence, std::vector<std::byte>(tie_size, std::byte{ 'A' }) });
  CHECK(tie.encoding_ == block_encoding::raw);
  auto small = compress_block({ sequence, { std::byte{ 'A' } } });
  CHECK(small.encoding_ == block_encoding::raw);
  std::vector<std::byte> uniform(alphabet_size);
  for (std::size_t symbol = 0; symbol < alphabet_size; ++symbol) {
    uniform.at(symbol) = static_cast<std::byte>(symbol);
  }
  auto const *original_storage = uniform.data();
  auto raw = compress_block({ sequence, std::move(uniform) });
  CHECK(raw.encoding_ == block_encoding::raw);
  CHECK(raw.payload_.data() == original_storage);
  auto first = compress_block({ sequence, std::vector<std::byte>(large_block, std::byte{ 'A' }) });
  auto second = compress_block({ sequence, std::vector<std::byte>(large_block, std::byte{ 'A' }) });
  REQUIRE(first.encoding_ == block_encoding::canonical_huffman);
  CHECK(first.lengths_ == second.lengths_);
  CHECK(first.payload_ == second.payload_);
  CHECK(first.padding_bits_ == second.padding_bits_);
  std::vector<std::byte> skewed(large_block, std::byte{ 'A' });
  skewed.back() = std::byte{ 'B' };
  CHECK(compress_block({ sequence, skewed }).encoding_ == block_encoding::canonical_huffman);
  frequency_table frequencies{};
  code_length_table lengths{};
  lengths.front() = max_canonical_bits + 1U;
  CHECK_FALSE(huffman_detail::encoded_bit_count(frequencies, lengths).has_value());
  lengths.front() = 1;
  frequencies.front() = std::numeric_limits<std::uint64_t>::max();
  lengths.at(1) = 1;
  frequencies.at(1) = 1;
  CHECK_FALSE(huffman_detail::encoded_bit_count(frequencies, lengths).has_value());
}

TEST_CASE("Independent canonical golden block decodes", "[huffman][codec]")
{
  auto decoded = dacoexec::test::valid_archive<dhf_decoder>(archive(golden()), { sample.size() });
  REQUIRE(decoded.size() == sample.size());
  for (std::size_t index = 0; index < sample.size(); ++index) {
    CHECK(decoded.at(index) == static_cast<std::byte>(sample.at(index)));
  }
}

TEST_CASE("Malformed canonical length tables fail at decoder boundary", "[huffman][codec]")
{
  auto block = golden();
  block.lengths_ = {};
  SECTION("oversubscribed")
  {
    block.lengths_.at(0) = 1;
    block.lengths_.at(1) = 1;
    block.lengths_.at(2) = 1;
  }
  SECTION("incomplete")
  {
    block.lengths_.at(0) = 2;
    block.lengths_.at(1) = 2;
  }
  SECTION("unsupported width") { block.lengths_.at(0) = max_canonical_bits + 1U; }
  SECTION("empty") {}
  CHECK(dacoexec::test::archive_error<dhf_decoder>(archive(block), { large_block }) == dacoexec::errc::invalid_frame);
}

TEST_CASE("Malformed Huffman payloads never return partial output", "[huffman][codec]")
{
  auto block = golden();
  SECTION("truncated payload") { block.payload_.pop_back(); }
  SECTION("output too short") { --block.uncompressed_size_; }
  SECTION("output too long") { block.uncompressed_size_ += 2; }
  SECTION("nonzero padding") { block.payload_.back() |= std::byte{ 1 }; }
  SECTION("extra payload byte") { block.payload_.push_back(std::byte{ 0 }); }
  SECTION("invalid singleton bit")
  {
    block.lengths_ = {};
    block.lengths_.front() = 1;
    block.payload_.front() = std::byte{ high_bit_value };
  }
  CHECK(dacoexec::test::archive_error<dhf_decoder>(archive(block), { large_block }) == dacoexec::errc::invalid_payload);
}

TEST_CASE("Huffman frame limit and total output budget are independent", "[huffman][codec]")
{
  auto const wire = archive(golden());
  for (auto limits :
    { dacoexec::huffman::limits{ sample.size(), 0 }, dacoexec::huffman::limits{ sample.size() - 1, sample.size() } }) {
    CHECK(dacoexec::test::archive_error<dhf_decoder>(wire, limits) == dacoexec::errc::output_limit_exceeded);
  }
}

TEST_CASE("Fixed seed random and skewed blocks round trip", "[huffman][codec]")
{
  // Fixed seed intentionally makes round-trip failures reproducible.
  std::mt19937 generator(random_seed);
  constexpr unsigned cases = 64;
  for (unsigned iteration = 0; iteration < cases; ++iteration) {
    std::vector<std::byte> bytes(generator() % large_block);
    for (auto &value : bytes) { value = static_cast<std::byte>(generator() % alphabet_size); }
    round_trip(bytes);
    for (auto &value : bytes) {
      if (generator() % alphabet_size != 0) { value = std::byte{ 'A' }; }
    }
    round_trip(bytes);
  }
}

TEST_CASE("Block decoder accepts maximum-width codewords", "[huffman][codec]")
{
  encoded_block block;
  block.encoding_ = block_encoding::canonical_huffman;
  block.uncompressed_size_ = 1;
  for (unsigned length = 1; length < max_canonical_bits; ++length) {
    block.lengths_.at(length - 1U) = static_cast<std::uint8_t>(length);
  }
  block.lengths_.at(max_canonical_bits - 1U) = max_canonical_bits;
  block.lengths_.at(max_canonical_bits) = max_canonical_bits;
  constexpr auto payload_size = max_canonical_bits / dacoexec::detail::support::bits_per_byte;
  block.payload_.assign(payload_size, static_cast<std::byte>(std::numeric_limits<std::uint8_t>::max()));
  constexpr std::uint32_t space_crc = 0xe96ccf45U;
  auto decoded = dacoexec::test::valid_archive<dhf_decoder>(archive(block, space_crc), { payload_size, 1 });
  CHECK(decoded == std::vector<std::byte>{ static_cast<std::byte>(max_canonical_bits) });
}

TEST_CASE("Compressible full alphabet uses the Huffman path", "[huffman][codec]")
{
  std::vector<std::byte> bytes(large_block, std::byte{ 'A' });
  for (std::size_t symbol = 0; symbol < alphabet_size; ++symbol) { bytes.push_back(static_cast<std::byte>(symbol)); }
  auto encoded = compress_block({ sequence, bytes });
  REQUIRE(encoded.encoding_ == block_encoding::canonical_huffman);
  for (auto const length : encoded.lengths_) { CHECK(length != 0); }
  round_trip(bytes);
}

TEST_CASE("Singleton compression matches fixed canonical output", "[huffman][codec]")
{
  static_assert(large_block % dacoexec::detail::support::bits_per_byte == 0);
  auto encoded = compress_block({ sequence, std::vector<std::byte>(large_block, std::byte{ 'A' }) });
  REQUIRE(encoded.encoding_ == block_encoding::canonical_huffman);
  code_length_table expected_lengths{};
  expected_lengths.at(static_cast<unsigned char>('A')) = 1;
  std::vector<std::byte> const expected_payload(large_block / dacoexec::detail::support::bits_per_byte, std::byte{ 0 });
  CHECK(encoded.sequence_ == sequence);
  CHECK(encoded.uncompressed_size_ == large_block);
  CHECK(encoded.lengths_ == expected_lengths);
  CHECK(encoded.payload_ == expected_payload);
  CHECK(encoded.padding_bits_ == 0);
}

TEST_CASE("Impossible Huffman output size fails before the length table", "[huffman][codec]")
{
  auto block = golden();
  block.uncompressed_size_ = std::numeric_limits<std::uint32_t>::max();
  auto const wire = archive(block);
  CHECK(dacoexec::test::archive_error<dhf_decoder>(wire, { large_block }) == dacoexec::errc::invalid_frame);
}
