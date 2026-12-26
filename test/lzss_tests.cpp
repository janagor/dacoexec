#include "archive_contract.hpp"
#include "support/archive_cases.hpp"
#include "support/encode_cases.hpp"
#include "support/native_body.hpp"
#include "support/native_contract.hpp"
#include "support/native_encode.hpp"
#include <catch2/catch_test_macros.hpp>
#include <cstddef>
#include <dacoexec/detail/lzss/input_frame.hpp>
#include <dacoexec/detail/lzss/pack.hpp>
#include <dacoexec/errc.hpp>
#include <dacoexec/lzss.hpp>
#include <dacoexec/lzss_decoder.hpp>
#include <filesystem>
#include <fstream>
#include <ios>
#include <iterator>
#include <span>
#include <vector>

namespace {
using bytes = std::vector<std::byte>;

auto encode_tokens(std::span<std::byte const> input) -> bytes
{ return dacoexec::test::pack_body<dacoexec::detail::lzss::pack>(input); }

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
  CHECK(dacoexec::test::valid_body<dacoexec::detail::lzss::packed_body>(body, plain.size()) == plain);
}

TEST_CASE("DSS1 rejects truncated and inconsistent token groups", "[lzss]")
{
  auto const rejects = [](bytes const &body, std::size_t size) -> void {
    CHECK(dacoexec::test::invalid_body<dacoexec::detail::lzss::packed_body>(body, size));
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
  contract::known_archives const known{ .empty_ = fixture("empty.dss"),
    .raw_ = fixture("raw.dss"),
    .compressed_ = fixture("repeat.dss"),
    .plain_ = bytes(sample_size, letter) };
  dacoexec::test::check_native_contract<lzss::decoder>(known);
  dacoexec::test::check_native_writer<lzss::decoder, lzss::encode_options>(known);
}

TEST_CASE("DSS1 frame limits must accommodate an expanded literal group", "[lzss][archive]")
{
  // Preserve the independent RAW fixture's plaintext size and checksum.
  // Its single literal Z becomes the two-byte compressed body 01 5a.
  auto wire = fixture("raw.dss");
  constexpr auto body = contract::archive_header + contract::frame_header;
  constexpr std::size_t payload_offset = 5;
  wire.at(contract::archive_header) = one;
  wire.at(contract::archive_header + payload_offset) = std::byte{ 2 };
  wire.insert(wire.begin() + body, one);
  CHECK(dacoexec::test::valid_archive<lzss::decoder>(wire, { .max_frame_size_ = 2, .max_output_bytes_ = 1 })
        == bytes{ std::byte{ 'Z' } });
  CHECK(dacoexec::test::archive_error<lzss::decoder>(std::span(wire).first(body), { .max_frame_size_ = 1 })
        == dacoexec::errc::output_limit_exceeded);
}

TEST_CASE("DSS1 resets history at full block boundaries", "[lzss][archive]")
{
  for (auto size : { contract::default_block, contract::max_block }) {
    bytes const plain(size + 1, letter);
    contract::span_sink encoded;
    auto const stats = dacoexec::test::encode_checked(plain, encoded, lzss::encode_options{ .block_size_ = size });
    CHECK(stats.frames_ == 2);
    CHECK(stats.input_bytes_ == plain.size());
    CHECK(stats.output_bytes_ == encoded.data_.size());
    REQUIRE(encoded.data_.size() > (2 * contract::frame_header) + 1);
    auto const last = encoded.data_.size() - (2 * contract::frame_header) - 1;
    CHECK(encoded.data_.at(last) == std::byte{ 0 });
    CHECK(dacoexec::test::valid_archive<lzss::decoder>(encoded.data_) == plain);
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
  CHECK(dacoexec::test::encode_checked(plain, sink, lzss::encode_options{}).frames_ == 1);
  CHECK(sink.data_ == fixture("tie.dss"));
  sink.data_.clear();
  auto wire = fixture("reset.dss");
  auto const bad = dacoexec::test::read_archive<lzss::decoder>(wire, sink, {});
  REQUIRE(bad.error_if());
  CHECK(bad.error_if()->code_ == dacoexec::errc::invalid_payload);
  CHECK(sink.data_ == bytes(sample_size, letter));
  CHECK(dacoexec::test::archive_error<lzss::decoder>(fixture("flags.dss")) == dacoexec::errc::invalid_payload);
}

TEST_CASE("lzss packs exact and undersized candidate buffers", "[lzss]")
{
  constexpr std::size_t trials = 65;
  constexpr std::size_t alphabets = 9;
  for (std::size_t i = 1; i < trials; ++i) {
    bytes plain(i);
    for (std::size_t j = 0; j < i; ++j) { plain.at(j) = static_cast<std::byte>(j % (1 + (i % alphabets))); }
    auto const expected = encode_tokens(plain);
    bytes actual(expected.size(), full);
    REQUIRE(dacoexec::detail::lzss::pack(plain, actual) == expected.size());
    REQUIRE(actual == expected);
    CHECK(dacoexec::test::valid_body<dacoexec::detail::lzss::packed_body>(actual, plain.size()) == plain);
    REQUIRE(dacoexec::detail::lzss::pack(plain, std::span(actual).first(actual.size() - 1)) == 0);
  }
}
