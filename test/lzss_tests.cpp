#include "archive_contract.hpp"
#include "error_test_utils.hpp"
#include "support/native_body.hpp"
#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers.hpp>
#include <cstddef>
#include <dacoexec/detail/lzss/archive_format.hpp>
#include <dacoexec/detail/lzss/input_frame.hpp>
#include <dacoexec/detail/lzss/tokens.hpp>
#include <dacoexec/detail/views/archive_decode.hpp>
#include <dacoexec/detail/views/archive_encode.hpp>
#include <dacoexec/error.hpp>
#include <dacoexec/lzss.hpp>
#include <filesystem>
#include <fstream>
#include <ios>
#include <iterator>
#include <span>
#include <vector>

namespace {
using bytes = std::vector<std::byte>;
using dacoexec::detail::lzss::encode_tokens;
using dacoexec::detail::lzss::decode_tokens;
constexpr std::byte letter{ 'A' };
constexpr std::byte one{ 1 };
constexpr std::byte zero{};
constexpr std::byte full{ 0xff };
}// namespace

// Literal wire examples and boundary values.
// NOLINTBEGIN(cppcoreguidelines-avoid-magic-numbers,readability-magic-numbers)
TEST_CASE("DSS1 flag groups and packed match boundaries", "[lzss]")
{
  auto const exact = [](bytes const &plain, bytes const &body) -> void {
    CHECK(encode_tokens(plain) == body);
    CHECK(decode_tokens(body, plain.size()) == plain);
    CHECK(dacoexec::test::valid_body<dacoexec::detail::lzss::packed_body>(body, plain.size()) == plain);
  };
  exact({}, {});
  exact(bytes(4, letter), { one, letter, zero, zero });
  exact(bytes(19, letter), { one, letter, zero, std::byte{ 0xf0 } });
  bytes plain;
  bytes body{ full };
  for (unsigned i = 0; i < 8; ++i) {
    plain.push_back(static_cast<std::byte>(i));
    body.push_back(plain.back());
  }
  exact(plain, body);
  plain.insert(plain.end(), { zero, one, std::byte{ 2 }, letter });
  body.insert(body.end(), { std::byte{ 2 }, std::byte{ 7 }, zero, letter });
  exact(plain, body);
  constexpr std::size_t window = 4096;
  plain.assign(window, zero);
  plain.front() = letter;
  plain.push_back(letter);
  plain.insert(plain.end(), 17, zero);
  body = encode_tokens(plain);
  REQUIRE(body.size() > 2);
  CHECK(body.at(body.size() - 2) == full);
  CHECK(body.back() == full);
  CHECK(decode_tokens(body, plain.size()) == plain);
  CHECK(dacoexec::test::valid_body<dacoexec::detail::lzss::packed_body>(body, plain.size()) == plain);
}

TEST_CASE("DSS1 rejects truncated and inconsistent token groups", "[lzss]")
{
  auto const rejects = [](bytes const &body, std::size_t size) -> void {
    CHECK(dacoexec::test::invalid_body<dacoexec::detail::lzss::packed_body>(body, size));
    CHECK_THROWS_MATCHES(
      decode_tokens(body, size), dacoexec::exception, dacoexec::test::error_is(dacoexec::errc::invalid_payload));
  };
  rejects({}, 1);
  rejects({ one }, 1);
  rejects({ zero, zero, zero }, 3);
  rejects({ one, letter, zero }, 4);
  rejects({ one, letter, one, zero }, 4);
  rejects({ one, letter, zero, zero }, 3);
  rejects({ full, letter }, 1);
  rejects({ one, letter, zero }, 1);
}

// NOLINTEND(cppcoreguidelines-avoid-magic-numbers,readability-magic-numbers)
namespace {
auto fixture(char const *name) -> bytes
{
  std::ifstream file(std::filesystem::path(DACOEXEC_FIXTURE_DIR) / "lzss" / name, std::ios::binary);
  REQUIRE(file.is_open());
  std::vector<char> const data{ std::istreambuf_iterator<char>(file), std::istreambuf_iterator<char>() };
  auto const view = std::as_bytes(std::span(data));
  return { view.begin(), view.end() };
}
}// namespace

namespace {
namespace lzss = dacoexec::lzss;
namespace contract = dacoexec::test::archive;
constexpr std::size_t sample_size = 6;
}// namespace

TEST_CASE("DSS1 follows the archive contract", "[lzss][archive]")
{
  using format = dacoexec::detail::lzss::stream_format;
  contract::check_contract(
    contract::facade{ .options_ = lzss::stream_options{},
      .limits_ = lzss::decode_options{},
      .compress_ = [](auto &source, auto options) -> auto { return lzss::compress(source, options); },
      .decompress_ = [](auto &source, auto options) -> auto { return lzss::decompress(source, options); },
      .compress_stream_ = [](auto &source, auto &&sink, auto options) -> auto {
        return lzss::compress_stream(source, sink, options);
      },
      .decompress_stream_ = [](auto &source, auto &&sink, auto options) -> auto {
        return lzss::decompress_stream(source, sink, options);
      },
      .encode_ = [](lzss::stream_options options) -> auto {
        return dacoexec::detail::views::archive_encode_closure<format>{ { .block_size_ = options.block_size_ } };
      },
      .decode_ = [](lzss::decode_options options) -> auto {
        return dacoexec::detail::views::archive_decode_closure<format>{ { .max_frame_size_ = options.max_frame_size_,
          .max_output_bytes_ = options.max_output_bytes_ } };
      } },
    { .empty_ = fixture("empty.dss"),
      .raw_ = fixture("raw.dss"),
      .compressed_ = fixture("repeat.dss"),
      .plain_ = bytes(sample_size, letter) });
}

TEST_CASE("DSS1 resets history at full block boundaries", "[lzss][archive]")
{
  for (auto size : { contract::default_block, contract::max_block }) {
    bytes const plain(size + 1, letter);
    contract::span_sink encoded;
    auto const stats = dacoexec::lzss::compress_stream(plain, encoded, { .block_size_ = size });
    CHECK(stats.frames_ == 2);
    CHECK(stats.input_bytes_ == plain.size());
    CHECK(stats.output_bytes_ == encoded.data_.size());
    REQUIRE(encoded.data_.size() > (2 * contract::frame_header) + 1);
    auto const last = encoded.data_.size() - (2 * contract::frame_header) - 1;
    CHECK(encoded.data_.at(last) == std::byte{ 0 });
    CHECK(dacoexec::lzss::decompress(encoded.data_) == plain);
  }
}

namespace {
struct templated_sink
{
  bytes data_;

  template<std::size_t extent> void write(std::span<std::byte const, extent> chunk)
  { data_.insert(data_.end(), chunk.begin(), chunk.end()); }
};
}// namespace

TEST_CASE("DSS1 uses RAW on ties and verifies independent frames before publication", "[lzss][archive]")
{
  templated_sink sink;
  bytes const plain(4, letter);
  CHECK(encode_tokens(plain).size() == plain.size());
  CHECK(lzss::compress_stream(plain, sink).frames_ == 1);
  CHECK(sink.data_ == fixture("tie.dss"));
  sink.data_.clear();
  CHECK_THROWS_MATCHES(lzss::decompress_stream(fixture("reset.dss"), sink),
    dacoexec::exception,
    dacoexec::test::error_is(dacoexec::errc::invalid_payload));
  CHECK(sink.data_ == bytes(sample_size, letter));
  CHECK_THROWS_MATCHES(lzss::decompress(fixture("flags.dss")),
    dacoexec::exception,
    dacoexec::test::error_is(dacoexec::errc::invalid_payload));
}
