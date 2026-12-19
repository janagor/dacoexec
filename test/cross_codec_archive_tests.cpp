#include "error_test_utils.hpp"
#include <catch2/catch_test_macros.hpp>
#include <cstddef>
#include <dacoexec/ans.hpp>
#include <dacoexec/arithmetic.hpp>
#include <dacoexec/huffman.hpp>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <span>
#include <string>
#include <utility>
#include <vector>

TEST_CASE("All seven codecs select compressed archive tags for zero input", "[codec][archive][compressed-tags]")
{
  std::vector<std::byte> const input(4096, std::byte{ 0 });
  auto const check = [&](auto const &archive, unsigned expected_tag, auto decode) {
    REQUIRE(archive.size() > 8);
    CHECK(std::to_integer<unsigned>(archive[8]) == expected_tag);
    CHECK(decode(archive) == input);
  };
  using arithmetic = dacoexec::arithmetic::entropy_coder;
  for (auto const &[coder, tag] : { std::pair{ arithmetic::static_range, 0x01U },
         std::pair{ arithmetic::adaptive_range, 0x02U },
         std::pair{ arithmetic::binary, 0x03U },
         std::pair{ arithmetic::context_binary, 0x04U } }) {
    CAPTURE(coder);
    check(dacoexec::arithmetic::compress(input, { .block_size_ = 1024, .coder_ = coder }),
      tag,
      [](auto const &archive) { return dacoexec::arithmetic::decompress(archive); });
  }
  using ans = dacoexec::ans::entropy_coder;
  for (auto const &[coder, tag] : { std::pair{ ans::rans, 0x01U }, std::pair{ ans::tans, 0x02U } }) {
    CAPTURE(coder);
    check(dacoexec::ans::compress(input, { .block_size_ = 1024, .coder_ = coder }), tag, [](auto const &archive) {
      return dacoexec::ans::decompress(archive);
    });
  }
  check(dacoexec::huffman::compress(input, { .block_size_ = 1024 }), 0x01U, [](auto const &archive) {
    return dacoexec::huffman::decompress(archive);
  });
}

namespace {
using bytes = std::vector<std::byte>;

auto read_fixture(std::filesystem::path const &path) -> bytes
{
  std::ifstream file(path, std::ios::binary);
  REQUIRE(file.is_open());
  std::vector<char> const data{ std::istreambuf_iterator<char>(file), std::istreambuf_iterator<char>() };
  auto const view = std::as_bytes(std::span(data));
  return { view.begin(), view.end() };
}

struct known_archives
{
  bytes empty_;
  bytes raw_;
  bytes compressed_;
  bytes plain_;
};

void check_wire(known_archives const &known, auto options, auto compress, auto decompress)
{
  constexpr std::size_t header = 8;
  constexpr std::size_t end = 13;
  constexpr std::size_t crc = 9;
  REQUIRE(known.empty_.size() == header + end);
  REQUIRE(known.raw_.size() == header + 2 * end + 1);
  REQUIRE(known.compressed_.size() > header + 2 * end);
  options.block_size_ = known.plain_.size();
  auto const check = [&](bytes const &plain, bytes const &wire) {
    CHECK(compress(plain, options) == wire);
    CHECK(decompress(wire) == plain);
  };
  check({}, known.empty_);
  check(known.plain_, known.compressed_);

  // Splice whole frozen frames, including metadata, without parsing or re-encoding them.
  auto mixed = known.compressed_;
  auto plain = known.plain_;
  auto const second = mixed.size() - end;
  mixed.resize(second);
  mixed.insert(mixed.end(), known.raw_.begin() + header, known.raw_.end());
  plain.push_back(known.raw_.at(header + end));
  check(plain, mixed);

  auto damaged = mixed;
  damaged.at(second + crc) ^= std::byte{ 1 };
  CHECK_THROWS_MATCHES(
    decompress(damaged), dacoexec::exception, dacoexec::test::error_is(dacoexec::errc::checksum_mismatch));
  mixed.pop_back();
  CHECK_THROWS_MATCHES(
    decompress(mixed), dacoexec::exception, dacoexec::test::error_is(dacoexec::errc::truncated_archive));

  auto two_blocks = known.compressed_;
  two_blocks.insert(two_blocks.end() - end, known.compressed_.begin() + header, known.compressed_.end() - end);
  plain = known.plain_;
  plain.insert(plain.end(), known.plain_.begin(), known.plain_.end());
  check(plain, two_blocks);
}
}// namespace

TEST_CASE("Legacy archives preserve complete wire bytes and rejection codes", "[codec][archive][compatibility]")
{
  using namespace dacoexec;
  auto const root = std::filesystem::path(DACOEXEC_FIXTURE_DIR);
  SECTION("DHF1")
  {
    constexpr std::size_t repeated = 294;
    check_wire(
      { read_fixture(root / "dhf1-empty.dhf"),
        read_fixture(root / "dhf1-one-byte.dhf"),
        read_fixture(root / "dhf1-repeated.dhf"),
        bytes(repeated, std::byte{ 'A' }) },
      huffman::stream_options{},
      [](auto &source, auto options) { return huffman::compress(source, options); },
      [](auto &source) { return huffman::decompress(source); });
  }
  SECTION("DAN1")
  {
    auto const corpus = root.parent_path().parent_path() / "fuzz_test" / "corpus" / "ans_decoder";
    constexpr std::size_t repeated = 4096;
    for (auto coder : { ans::entropy_coder::rans, ans::entropy_coder::tans }) {
      CAPTURE(coder);
      auto const wire = coder == ans::entropy_coder::rans ? corpus / "repeated.dan" : root / "tans-repeated.dan";
      check_wire(
        { read_fixture(corpus / "empty.dan"),
          read_fixture(corpus / "raw.dan"),
          read_fixture(wire),
          bytes(repeated, std::byte{ 'A' }) },
        ans::stream_options{ .coder_ = coder },
        [](auto &source, auto options) { return ans::compress(source, options); },
        [](auto &source) { return ans::decompress(source); });
    }
  }
  SECTION("DAC1")
  {
    using coder = arithmetic::entropy_coder;
    auto const dir = root / "dac1";
    for (auto const &[selected, name] : { std::pair{ coder::static_range, "static-golden" },
           std::pair{ coder::adaptive_range, "adaptive-repeated" },
           std::pair{ coder::binary, "binary-zeros" },
           std::pair{ coder::context_binary, "context-mixed" } }) {
      CAPTURE(name);
      check_wire(
        { read_fixture(dir / "empty.dac"),
          read_fixture(dir / "raw.dac"),
          read_fixture(dir / (std::string(name) + ".dac")),
          read_fixture(dir / (std::string(name) + ".bin")) },
        arithmetic::stream_options{ .coder_ = selected },
        [](auto &source, auto options) { return arithmetic::compress(source, options); },
        [](auto &source) { return arithmetic::decompress(source); });
    }
  }
}
