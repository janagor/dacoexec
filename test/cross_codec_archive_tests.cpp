#include "archive_contract.hpp"
#include "error_test_utils.hpp"
#include "support/archive_cases.hpp"
#include "support/codec_cases.hpp"
#include "support/encode_cases.hpp"
#include <algorithm>
#include <catch2/catch_message.hpp>
#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers.hpp>
#include <cstddef>
#include <dacoexec/adaptive_huffman.hpp>
#include <dacoexec/adaptive_huffman_decoder.hpp>
#include <dacoexec/ans.hpp>
#include <dacoexec/arithmetic.hpp>
#include <dacoexec/bwt_rle.hpp>
#include <dacoexec/bwt_rle_decoder.hpp>
#include <dacoexec/context_range.hpp>
#include <dacoexec/context_range_decoder.hpp>
#include <dacoexec/error.hpp>
#include <dacoexec/fse.hpp>
#include <dacoexec/fse_decoder.hpp>
#include <dacoexec/huffman.hpp>
#include <dacoexec/huffman_decoder.hpp>
#include <dacoexec/lz77.hpp>
#include <dacoexec/lz77_decoder.hpp>
#include <dacoexec/lz78.hpp>
#include <dacoexec/lz78_decoder.hpp>
#include <dacoexec/lzss.hpp>
#include <dacoexec/lzss_decoder.hpp>
#include <dacoexec/lzw.hpp>
#include <dacoexec/lzw_decoder.hpp>
#include <dacoexec/ppm.hpp>
#include <dacoexec/ppm3.hpp>
#include <dacoexec/ppm3_decoder.hpp>
#include <dacoexec/ppm_decoder.hpp>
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
  check(dacoexec::test::encode_bytes<dacoexec::ppm3::encode_options>(
          input, { .block_size_ = block_size, .coder_ = dacoexec::ppm3::entropy_coder::ppm_d }),
    2U,
    [](auto const &archive) -> auto { return dacoexec::test::valid_archive<dacoexec::ppm3::decoder>(archive); });
  check(dacoexec::test::encode_bytes<dacoexec::ppm3::encode_options>(
          input, { .block_size_ = block_size, .coder_ = dacoexec::ppm3::entropy_coder::ppm_c }),
    1U,
    [](auto const &archive) -> auto { return dacoexec::test::valid_archive<dacoexec::ppm3::decoder>(archive); });
  check(dacoexec::test::encode_bytes<dacoexec::context_range::encode_options>(
          input, { .block_size_ = block_size, .coder_ = dacoexec::context_range::entropy_coder::range2 }),
    2U,
    [](auto const &archive) -> auto {
      return dacoexec::test::valid_archive<dacoexec::context_range::decoder>(archive);
    });
  check(dacoexec::test::encode_bytes<dacoexec::context_range::encode_options>(
          input, { .block_size_ = block_size, .coder_ = dacoexec::context_range::entropy_coder::range1 }),
    1U,
    [](auto const &archive) -> auto {
      return dacoexec::test::valid_archive<dacoexec::context_range::decoder>(archive);
    });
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
  for (auto const &[coder, tag] :
    { std::pair{ ans::rans, 0x01U }, std::pair{ ans::tans, 0x02U }, std::pair{ ans::rans4, 0x03U } }) {
    CAPTURE(coder);
    check(dacoexec::ans::compress(input, { .block_size_ = block_size, .coder_ = coder }),
      tag,
      [](auto const &archive) -> auto { return dacoexec::ans::decompress(archive); });
  }
  check(dacoexec::test::encode_bytes<dacoexec::rle::encode_options>(input, { .block_size_ = block_size }),
    0x01U,
    [&](auto const &archive) -> auto {
      dacoexec::test::archive::span_sink sink;
      REQUIRE(
        dacoexec::test::read_archive<dacoexec::rle::decoder>(archive, sink, { block_size, input.size() }).has_value());
      return sink.data_;
    });
  check(dacoexec::test::encode_bytes<dacoexec::lz77::encode_options>(input, { .block_size_ = block_size }),
    0x01U,
    [](auto const &archive) -> auto { return dacoexec::test::valid_archive<dacoexec::lz77::decoder>(archive); });
  check(dacoexec::test::encode_bytes<dacoexec::lzss::encode_options>(input, { .block_size_ = block_size }),
    0x01U,
    [](auto const &archive) -> auto { return dacoexec::test::valid_archive<dacoexec::lzss::decoder>(archive); });
  check(dacoexec::test::encode_bytes<dacoexec::adaptive_huffman::encode_options>(input, { .block_size_ = block_size }),
    0x01U,
    [](auto const &archive) -> auto {
      return dacoexec::test::valid_archive<dacoexec::adaptive_huffman::decoder>(archive);
    });
  check(dacoexec::test::encode_bytes<dacoexec::lz78::encode_options>(input, { .block_size_ = block_size }),
    0x01U,
    [](auto const &archive) -> auto { return dacoexec::test::valid_archive<dacoexec::lz78::decoder>(archive); });
  check(dacoexec::test::encode_bytes<dacoexec::lzw::encode_options>(input, { .block_size_ = block_size }),
    0x01U,
    [](auto const &archive) -> auto { return dacoexec::test::valid_archive<dacoexec::lzw::decoder>(archive); });
  check(dacoexec::test::encode_bytes<dacoexec::bwt_rle::encode_options>(input, { .block_size_ = block_size }),
    0x01U,
    [](auto const &archive) -> auto { return dacoexec::test::valid_archive<dacoexec::bwt_rle::decoder>(archive); });
  check(dacoexec::test::encode_bytes<dacoexec::ppm::encode_options>(input, { .block_size_ = block_size }),
    0x01U,
    [](auto const &archive) -> auto { return dacoexec::test::valid_archive<dacoexec::ppm::decoder>(archive); });
  check(dacoexec::test::encode_bytes<dacoexec::fse::encode_options>(input, { .block_size_ = block_size }),
    0x00U,
    [](auto const &archive) -> auto { return dacoexec::test::valid_archive<dacoexec::fse::decoder>(archive); });
  check(dacoexec::test::encode_bytes<dacoexec::huffman::encode_options>(input, { .block_size_ = block_size }),
    0x01U,
    [](auto const &archive) -> auto { return dacoexec::test::valid_archive<dacoexec::huffman::decoder>(archive); });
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
    auto const plain = bytes(repeated, std::byte{ 'A' });
    auto const compressed = read_fixture(root / "dhf1-repeated.dhf");
    auto const raw = read_fixture(root / "dhf1-one-byte.dhf");
    auto const empty = read_fixture(root / "dhf1-empty.dhf");
    CHECK(dacoexec::test::encode_bytes<dacoexec::huffman::encode_options>(bytes{}) == empty);
    CHECK(dacoexec::test::encode_bytes<dacoexec::huffman::encode_options>(bytes{ std::byte{ 'x' } }) == raw);
    CHECK(dacoexec::test::encode_bytes<dacoexec::huffman::encode_options>(plain) == compressed);
    CHECK(
      dacoexec::test::encode_bytes<dacoexec::huffman::encode_options>(bytes(repeated - 1)).at(contract::archive_header)
      == std::byte{ 0 });
    CHECK(dacoexec::test::encode_bytes<dacoexec::huffman::encode_options>(bytes(repeated)).at(contract::archive_header)
          == std::byte{ 1 });
    CHECK(dacoexec::test::valid_archive<huffman::decoder>(empty, { 1, 0 }).empty());
    CHECK(dacoexec::test::valid_archive<huffman::decoder>(raw, { 1, 1 }) == bytes{ std::byte{ 'x' } });
    CHECK(dacoexec::test::valid_archive<huffman::decoder>(compressed, { repeated, repeated }) == plain);
    CHECK(dacoexec::test::archive_error<huffman::decoder>(compressed, { repeated, repeated - 1 })
          == dacoexec::errc::output_limit_exceeded);
    auto damaged = compressed;
    damaged.at(damaged.size() - contract::frame_header - 1) ^= std::byte{ 1 };
    CHECK(dacoexec::test::archive_error<huffman::decoder>(damaged) == dacoexec::errc::invalid_payload);
  }
  SECTION("DAN1")
  {
    auto const corpus = root.parent_path().parent_path() / "fuzz_test" / "corpus" / "ans_decoder";
    constexpr std::size_t repeated = 4096;

    struct example
    {
      ans::entropy_coder coder_;
      std::filesystem::path wire_;
      std::size_t tie_;
    };

    for (auto const &[coder, wire, tie] :
      { example{ .coder_ = ans::entropy_coder::rans, .wire_ = corpus / "repeated.dan", .tie_ = 10 },
        example{ .coder_ = ans::entropy_coder::tans, .wire_ = root / "tans-repeated.dan", .tie_ = 14 },
        example{ .coder_ = ans::entropy_coder::rans4, .wire_ = root / "rans4" / "repeated.dan", .tie_ = 22 } }) {
      CAPTURE(coder);
      check_legacy({ .empty_ = read_fixture(corpus / "empty.dan"),
                     .raw_ = read_fixture(corpus / "raw.dan"),
                     .compressed_ = read_fixture(wire),
                     .plain_ = bytes(repeated, std::byte{ 'A' }) },
        tie,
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
  constexpr std::size_t native_profiles = 21;
  REQUIRE(cases.size() == native_profiles);
  for_each_codec<bytes const, sink, bytes const, sink>(
    [&](char const *reader, std::string_view magic, auto, auto decode, auto) -> void {
      if (magic.empty()) { return; }
      bytes mixed;
      bytes expected;
      for (auto const &[writer, format, wire] : cases) {
        CAPTURE(writer, reader);
        sink output;
        if (magic == format) {
          static_cast<void>(dacoexec::test::checked_stats(decode(wire, output, {})));
          CHECK(output.data_ == plain);
          // Keep the first header and the last END when splicing compatible profiles.
          if (mixed.empty()) {
            mixed = wire;
          } else {
            mixed.resize(mixed.size() - dacoexec::test::archive::frame_header);
            mixed.insert(mixed.end(), wire.begin() + dacoexec::test::archive::archive_header, wire.end());
          }
          expected.insert(expected.end(), plain.begin(), plain.end());
        } else {
          if constexpr (requires { decode(wire, output, {}).error_if(); }) {
            auto const status = decode(wire, output, {});
            REQUIRE(status.error_if());
            CHECK(status.error_if()->code_ == dacoexec::errc::invalid_archive);
          } else {
            CHECK_THROWS_MATCHES(static_cast<void>(decode(wire, output, {})),
              dacoexec::exception,
              error_is(dacoexec::errc::invalid_archive));
          }
          CHECK(output.data_.empty());
        }
      }
      sink restored;
      auto const stats = dacoexec::test::checked_stats(decode(mixed, restored, {}));
      CHECK(restored.data_ == expected);
      CHECK(stats.output_bytes_ == expected.size());
      CHECK(stats.input_bytes_ == mixed.size());
    });
}

TEST_CASE("DAN1 interleaves rANS4 with legacy coders and rejects a bad lane before publication",
  "[ans][rans4][archive]")
{
  namespace ans = dacoexec::ans;
  namespace contract = dacoexec::test::archive;
  auto const corpus =
    std::filesystem::path(DACOEXEC_FIXTURE_DIR).parent_path().parent_path() / "fuzz_test" / "corpus" / "ans_decoder";
  auto const four = read_fixture(corpus / "rans4.dan");
  std::string input;
  constexpr unsigned repetitions = 16;
  for (unsigned i = 0; i < repetitions; ++i) { input += "ABBAABAB"; }
  REQUIRE(ans::compress(input, { .coder_ = ans::entropy_coder::rans4 }) == four);
  for (std::size_t length = 0; length < four.size(); ++length) {
    CHECK_THROWS_MATCHES(ans::decompress(std::span(four).first(length)),
      dacoexec::exception,
      dacoexec::test::error_is(dacoexec::errc::truncated_archive));
  }
  auto short_header = four;
  constexpr std::size_t payload_size_offset = contract::archive_header + 5;
  constexpr std::byte short_state_prefix{ 15 };
  short_header.at(payload_size_offset) = short_state_prefix;
  CHECK_THROWS_MATCHES(
    ans::decompress(short_header), dacoexec::exception, dacoexec::test::error_is(dacoexec::errc::invalid_frame));
  std::string const first(input.size(), 'X');
  std::string const last(input.size(), 'Z');
  auto mixed = ans::compress(first);
  auto const table = ans::compress(last, { .coder_ = ans::entropy_coder::tans });
  REQUIRE(mixed.at(contract::archive_header) == std::byte{ 1 });
  REQUIRE(table.at(contract::archive_header) == std::byte{ 2 });
  auto const append = [&](bytes const &frame) -> void {
    mixed.resize(mixed.size() - contract::frame_header);
    mixed.insert(mixed.end(), frame.begin() + contract::archive_header, frame.end());
  };
  append(four);
  append(table);
  auto const plain = first + input + last;
  bytes output;
  auto const stats = ans::decompress_stream(mixed, std::back_inserter(output));
  CHECK(stats.frames_ == 3);
  CHECK(stats.input_bytes_ == mixed.size());
  CHECK(stats.output_bytes_ == plain.size());
  CHECK(std::ranges::equal(output, std::as_bytes(std::span(plain))));
  append(read_fixture(corpus / "rans4-invalid.dan"));
  bytes prefix;
  CHECK_THROWS_MATCHES(ans::decompress_stream(mixed, std::back_inserter(prefix)),
    dacoexec::exception,
    dacoexec::test::error_is(dacoexec::errc::invalid_payload));
  CHECK(prefix == output);
}
