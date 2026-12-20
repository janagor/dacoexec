#include "archive_contract.hpp"
#include "error_test_utils.hpp"
#include "support/codec_cases.hpp"
#include <algorithm>
#include <catch2/catch_message.hpp>
#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers.hpp>
#include <cstddef>
#include <dacoexec/adaptive_huffman.hpp>
#include <dacoexec/ans.hpp>
#include <dacoexec/arithmetic.hpp>
#include <dacoexec/bwt_rle.hpp>
#include <dacoexec/context_range.hpp>
#include <dacoexec/error.hpp>
#include <dacoexec/fse.hpp>
#include <dacoexec/huffman.hpp>
#include <dacoexec/lz77.hpp>
#include <dacoexec/lz78.hpp>
#include <dacoexec/lzss.hpp>
#include <dacoexec/lzw.hpp>
#include <dacoexec/ppm.hpp>
#include <dacoexec/ppm3.hpp>
#include <dacoexec/rle.hpp>
#include <dacoexec/views.hpp>
#include <filesystem>
#include <fstream>
#include <ios>
#include <iterator>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

TEST_CASE("Codecs select their expected archive tags for zero input", "[codec][archive][compressed-tags]")
{
  constexpr std::size_t block_size = 1024;
  std::vector<std::byte> const input(4 * block_size, std::byte{ 0 });
  auto const check = [&](auto const &archive, unsigned expected_tag, auto decode) -> void {
    REQUIRE(archive.size() > 8);
    CHECK(std::to_integer<unsigned>(archive.at(8)) == expected_tag);
    CHECK(decode(archive) == input);
  };
  using arithmetic = dacoexec::arithmetic::entropy_coder;
  check(dacoexec::ppm3::compress(input, { .block_size_ = block_size, .coder_ = dacoexec::ppm3::entropy_coder::ppm_d }),
    2U,
    [](auto const &archive) -> auto { return dacoexec::ppm3::decompress(archive); });
  check(dacoexec::ppm3::compress(input, { .block_size_ = block_size, .coder_ = dacoexec::ppm3::entropy_coder::ppm_c }),
    1U,
    [](auto const &archive) -> auto { return dacoexec::ppm3::decompress(archive); });
  check(dacoexec::context_range::compress(
          input, { .block_size_ = block_size, .coder_ = dacoexec::context_range::entropy_coder::range2 }),
    2U,
    [](auto const &archive) -> auto { return dacoexec::context_range::decompress(archive); });
  check(dacoexec::context_range::compress(
          input, { .block_size_ = block_size, .coder_ = dacoexec::context_range::entropy_coder::range1 }),
    1U,
    [](auto const &archive) -> auto { return dacoexec::context_range::decompress(archive); });
  for (auto const &[coder, tag] : { std::pair{ arithmetic::static_range, 0x01U },
         std::pair{ arithmetic::adaptive_range, 0x02U },
         std::pair{ arithmetic::binary, 0x03U },
         std::pair{ arithmetic::context_binary, 0x04U } }) {
    CAPTURE(coder);
    check(dacoexec::arithmetic::compress(input, { .block_size_ = block_size, .coder_ = coder }),
      tag,
      [](auto const &archive) -> auto { return dacoexec::arithmetic::decompress(archive); });
  }
  using ans = dacoexec::ans::entropy_coder;
  for (auto const &[coder, tag] : { std::pair{ ans::rans, 0x01U }, std::pair{ ans::tans, 0x02U } }) {
    CAPTURE(coder);
    check(dacoexec::ans::compress(input, { .block_size_ = block_size, .coder_ = coder }),
      tag,
      [](auto const &archive) -> auto { return dacoexec::ans::decompress(archive); });
  }
  check(dacoexec::rle::compress(input, { .block_size_ = block_size }), 0x01U, [](auto const &archive) -> auto {
    return dacoexec::rle::decompress(archive);
  });
  check(dacoexec::lz77::compress(input, { .block_size_ = block_size }), 0x01U, [](auto const &archive) -> auto {
    return dacoexec::lz77::decompress(archive);
  });
  check(dacoexec::lzss::compress(input, { .block_size_ = block_size }), 0x01U, [](auto const &archive) -> auto {
    return dacoexec::lzss::decompress(archive);
  });
  check(dacoexec::adaptive_huffman::compress(input, { .block_size_ = block_size }),
    0x01U,
    [](auto const &archive) -> auto { return dacoexec::adaptive_huffman::decompress(archive); });
  check(dacoexec::lz78::compress(input, { .block_size_ = block_size }), 0x01U, [](auto const &archive) -> auto {
    return dacoexec::lz78::decompress(archive);
  });
  check(dacoexec::lzw::compress(input, { .block_size_ = block_size }), 0x01U, [](auto const &archive) -> auto {
    return dacoexec::lzw::decompress(archive);
  });
  check(dacoexec::bwt_rle::compress(input, { .block_size_ = block_size }), 0x01U, [](auto const &archive) -> auto {
    return dacoexec::bwt_rle::decompress(archive);
  });
  check(dacoexec::ppm::compress(input, { .block_size_ = block_size }), 0x01U, [](auto const &archive) -> auto {
    return dacoexec::ppm::decompress(archive);
  });
  check(dacoexec::fse::compress(input, { .block_size_ = block_size }), 0x00U, [](auto const &archive) -> auto {
    return dacoexec::fse::decompress(archive);
  });
  check(dacoexec::huffman::compress(input, { .block_size_ = block_size }), 0x01U, [](auto const &archive) -> auto {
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

// Each fixture ends in padding, a terminal state or a bit count. The low
// bit of its last body byte specifically violates the payload contract.
void check_legacy(dacoexec::test::archive::known_archives const &known, std::size_t tie, auto const &api)
{
  namespace contract = dacoexec::test::archive;
  contract::check_contract(api, known);
  auto damaged = known.compressed_;
  damaged.at(damaged.size() - contract::frame_header - 1) ^= std::byte{ 1 };
  contract::check_publication(api, damaged, {}, api.limits_, dacoexec::errc::invalid_payload);

  // The repeated-zero candidate costs exactly tie bytes including metadata.
  // One additional zero makes the compressed representation strictly cheaper.
  auto const tag = [&](std::size_t size) -> std::byte {
    bytes const input(size);
    return api.compress_(input, api.options_).at(contract::archive_header);
  };
  CHECK(tag(tie) == known.raw_.at(contract::archive_header));
  CHECK(tag(tie + 1) == known.compressed_.at(contract::archive_header));
}
}// namespace

TEST_CASE("Legacy archives preserve complete wire bytes and rejection codes", "[codec][archive][compatibility]")
{
  namespace huffman = dacoexec::huffman;
  namespace ans = dacoexec::ans;
  namespace arithmetic = dacoexec::arithmetic;
  namespace views = dacoexec::views;
  namespace contract = dacoexec::test::archive;
  auto const root = std::filesystem::path(DACOEXEC_FIXTURE_DIR);
  SECTION("DHF1")
  {
    constexpr std::size_t repeated = 294;
    check_legacy({ .empty_ = read_fixture(root / "dhf1-empty.dhf"),
                   .raw_ = read_fixture(root / "dhf1-one-byte.dhf"),
                   .compressed_ = read_fixture(root / "dhf1-repeated.dhf"),
                   .plain_ = bytes(repeated, std::byte{ 'A' }) },
      repeated - 1,
      contract::facade{ .options_ = huffman::stream_options{},
        .limits_ = huffman::decode_options{},
        .compress_ = [](auto &source, auto options) -> auto { return huffman::compress(source, options); },
        .decompress_ = [](auto &source, auto options) -> auto { return huffman::decompress(source, options); },
        .compress_stream_ = [](auto &source, auto &&sink, auto options) -> auto {
          return huffman::compress_stream(source, sink, options);
        },
        .decompress_stream_ = [](auto &source, auto &&sink, auto options) -> auto {
          return huffman::decompress_stream(source, sink, options);
        },
        .encode_ = views::encode::huffman,
        .decode_ = views::decode::huffman });
  }
  SECTION("DAN1")
  {
    auto const corpus = root.parent_path().parent_path() / "fuzz_test" / "corpus" / "ans_decoder";
    constexpr std::size_t repeated = 4096;
    constexpr std::size_t rans_tie = 10;
    constexpr std::size_t tans_tie = 14;
    for (auto coder : { ans::entropy_coder::rans, ans::entropy_coder::tans }) {
      CAPTURE(coder);
      auto const wire = coder == ans::entropy_coder::rans ? corpus / "repeated.dan" : root / "tans-repeated.dan";
      check_legacy({ .empty_ = read_fixture(corpus / "empty.dan"),
                     .raw_ = read_fixture(corpus / "raw.dan"),
                     .compressed_ = read_fixture(wire),
                     .plain_ = bytes(repeated, std::byte{ 'A' }) },
        coder == ans::entropy_coder::rans ? rans_tie : tans_tie,
        contract::facade{ .options_ = ans::stream_options{ .coder_ = coder },
          .limits_ = ans::decode_options{},
          .compress_ = [](auto &source, auto options) -> auto { return ans::compress(source, options); },
          .decompress_ = [](auto &source, auto options) -> auto { return ans::decompress(source, options); },
          .compress_stream_ = [](auto &source, auto &&sink, auto options) -> auto {
            return ans::compress_stream(source, sink, options);
          },
          .decompress_stream_ = [](auto &source, auto &&sink, auto options) -> auto {
            return ans::decompress_stream(source, sink, options);
          },
          .encode_ = views::encode::ans,
          .decode_ = views::decode::ans });
    }
  }
  SECTION("DAC1")
  {
    using coder = arithmetic::entropy_coder;
    auto const dir = root / "dac1";

    struct example
    {
      coder selected_;
      char const *name_;
      std::size_t tie_;
    };

    for (auto const &[selected, name, tie] :
      { example{ .selected_ = coder::static_range, .name_ = "static-golden", .tie_ = 11 },
        example{ .selected_ = coder::adaptive_range, .name_ = "adaptive-repeated", .tie_ = 15 },
        example{ .selected_ = coder::binary, .name_ = "binary-zeros", .tie_ = 9 },
        example{ .selected_ = coder::context_binary, .name_ = "context-mixed", .tie_ = 8 } }) {
      CAPTURE(name);
      check_legacy({ .empty_ = read_fixture(dir / "empty.dac"),
                     .raw_ = read_fixture(dir / "raw.dac"),
                     .compressed_ = read_fixture(dir / (std::string(name) + ".dac")),
                     .plain_ = read_fixture(dir / (std::string(name) + ".bin")) },
        tie,
        contract::facade{ .options_ = arithmetic::stream_options{ .coder_ = selected },
          .limits_ = arithmetic::decode_options{},
          .compress_ = [](auto &source, auto options) -> auto { return arithmetic::compress(source, options); },
          .decompress_ = [](auto &source, auto options) -> auto { return arithmetic::decompress(source, options); },
          .compress_stream_ = [](auto &source, auto &&sink, auto options) -> auto {
            return arithmetic::compress_stream(source, sink, options);
          },
          .decompress_stream_ = [](auto &source, auto &&sink, auto options) -> auto {
            return arithmetic::decompress_stream(source, sink, options);
          },
          .encode_ = views::encode::arithmetic,
          .decode_ = views::decode::arithmetic });
    }
  }
}

TEST_CASE("Native readers reject every foreign magic before publishing bytes", "[codec][archive][matrix]")
{
  using dacoexec::test::for_each_codec;
  using dacoexec::test::error_is;
  using sink = dacoexec::test::archive::span_sink;

  struct sample
  {
    std::string_view selector_;
    std::string_view magic_;
    bytes wire_;
  };

  constexpr std::size_t size = 1024;
  constexpr std::size_t run_length = 16;
  bytes plain(size);
  for (std::size_t i = 0; i < plain.size(); ++i) { plain.at(i) = static_cast<std::byte>((i / run_length) % 2); }
  std::vector<sample> cases;
  for_each_codec<bytes const, sink, bytes const, sink>(
    [&](char const *selector, std::string_view magic, auto encode, auto, auto options) -> void {
      if (magic.empty()) { return; }
      sink wire;
      static_cast<void>(encode(plain, wire, options));
      REQUIRE(wire.data_.size() > dacoexec::test::archive::archive_header);
      CHECK(wire.data_.at(dacoexec::test::archive::archive_header) != std::byte{});
      CHECK(std::ranges::equal(std::span(wire.data_).first(magic.size()), std::as_bytes(std::span(magic))));
      cases.push_back({ .selector_ = selector, .magic_ = magic, .wire_ = std::move(wire.data_) });
    });
  for_each_codec<bytes const, sink, bytes const, sink>(
    [&](char const *reader, std::string_view magic, auto, auto decode, auto) -> void {
      if (magic.empty()) { return; }
      for (auto const &[writer, format, wire] : cases) {
        CAPTURE(writer, reader);
        sink output;
        if (magic == format) {
          static_cast<void>(decode(wire, output, {}));
          CHECK(output.data_ == plain);
        } else {
          CHECK_THROWS_MATCHES(static_cast<void>(decode(wire, output, {})),
            dacoexec::exception,
            error_is(dacoexec::errc::invalid_archive));
          CHECK(output.data_.empty());
        }
      }
    });
}
