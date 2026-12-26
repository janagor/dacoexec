#include "archive_contract.hpp"
#include "error_test_utils.hpp"
#include "support/native_body.hpp"
#include <algorithm>
#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers.hpp>
#include <cstddef>
#include <cstdint>
#include <dacoexec/bwt.hpp>
#include <dacoexec/bwt_rle.hpp>
#include <dacoexec/detail/bwt_rle/input_frame.hpp>
#include <dacoexec/detail/bwt_rle/payload.hpp>
#include <dacoexec/detail/rle/packets.hpp>
#include <dacoexec/detail/support/endian.hpp>
#include <dacoexec/error.hpp>
#include <dacoexec/mtf.hpp>
#include <dacoexec/views.hpp>
#include <filesystem>
#include <fstream>
#include <ios>
#include <iterator>
#include <ranges>
#include <span>
#include <string_view>
#include <utility>
#include <vector>

namespace {
namespace payload = dacoexec::detail::bwt_rle;
using bytes = std::vector<std::byte>;
constexpr std::size_t row_size = sizeof(std::uint32_t);

auto check_stages(std::span<std::byte const> plain) -> void
{
  auto const block = dacoexec::bwt::transform(plain);
  auto const ranks = dacoexec::mtf::encode(block.last_column_);
  auto const body = payload::encode_payload(plain);
  REQUIRE(body.size() > row_size);
  auto const wire = std::span(body);
  CHECK(dacoexec::detail::support::read_u32_le(wire.first<row_size>()) == block.primary_index_);
  auto const packets = wire.subspan(row_size);
  CHECK(std::ranges::equal(packets, dacoexec::detail::rle::encode_packets(ranks)));
  auto const decoded = dacoexec::detail::rle::decode_packets(packets, plain.size());
  CHECK(decoded == ranks);
  CHECK(dacoexec::mtf::decode(decoded) == block.last_column_);
  CHECK(std::ranges::equal(payload::decode_payload(body, plain.size()), plain));
  CHECK(std::ranges::equal(dacoexec::test::valid_body<payload::packed_body>(body, plain.size()), plain));
}
}// namespace

TEST_CASE("DBR1 matches standalone BWT, MTF and RLE stages before fallback", "[bwt_rle]")
{
  for (std::string_view const text : { "a", "banana", "bababa", "the quick brown fox" }) {
    check_stages(std::as_bytes(std::span(text)));
  }
  constexpr auto alphabet = 256U;
  bytes descending;
  for (auto i = alphabet; i > 0; --i) { descending.push_back(static_cast<std::byte>(i - 1)); }
  descending.push_back(std::byte{});
  check_stages(descending);
  check_stages(bytes(dacoexec::detail::codec::step_slice + 1, std::byte{ 1 }));
  check_stages(bytes((2 * dacoexec::detail::rle::max_run) + 1));
}

TEST_CASE("DBR1 rejects invalid primary rows and incomplete or excessive rank expansions", "[bwt_rle]")
{
  constexpr std::size_t size = 6;
  constexpr auto run = 0x83U;
  auto const reject = [](bytes const &body) -> void {
    CHECK(dacoexec::test::invalid_body<payload::packed_body>(body, size));
    CHECK_THROWS_MATCHES(payload::decode_payload(body, size),
      dacoexec::exception,
      dacoexec::test::error_is(dacoexec::errc::invalid_payload));
  };
  for (std::size_t length = 0; length <= row_size; ++length) { reject(bytes(length)); }
  bytes body(row_size);
  body.push_back(std::byte{ run });
  reject(body);
  body.push_back(std::byte{});
  CHECK(payload::decode_payload(body, size) == bytes(size));
  body.front() = std::byte{ size };
  reject(body);
  body.front() = std::byte{};
  body.at(row_size) = std::byte{ run - 1 };
  reject(body);
  body.at(row_size) = std::byte{ run + 1 };
  reject(body);
  body.at(row_size) = std::byte{ run };
  body.insert(body.end(), { std::byte{}, std::byte{} });
  reject(body);
}

namespace {
auto fixture(char const *name) -> bytes
{
  std::ifstream file(std::filesystem::path(DACOEXEC_FIXTURE_DIR) / "bwt_rle" / name, std::ios::binary);
  REQUIRE(file.is_open());
  std::vector<char> const data{ std::istreambuf_iterator<char>(file), std::istreambuf_iterator<char>() };
  auto const view = std::as_bytes(std::span(data));
  return { view.begin(), view.end() };
}
}// namespace

namespace {
constexpr std::byte byte_a{ 'A' };
namespace bwt_rle = dacoexec::bwt_rle;
namespace contract = dacoexec::test::archive;
constexpr std::size_t sample_size = 9;
}// namespace

TEST_CASE("DBR1 counts the primary row in RAW ties and accepts expanded compressed frames", "[bwt_rle][archive]")
{
  constexpr std::size_t tie_size = 8;
  bytes const tie(tie_size, byte_a);
  CHECK(payload::encode_payload(tie).size() == tie.size());
  CHECK(bwt_rle::compress(tie) == fixture("tie.dbr"));
  auto const expanded = fixture("expanded.dbr");
  constexpr std::size_t payload_size = 6;
  CHECK(bwt_rle::decompress(expanded, { .max_frame_size_ = payload_size }) == bytes{ byte_a });
  auto const header = std::span(expanded).first(contract::archive_header + contract::frame_header);
  CHECK_THROWS_MATCHES(bwt_rle::decompress(header, { .max_frame_size_ = payload_size - 1 }),
    dacoexec::exception,
    dacoexec::test::error_is(dacoexec::errc::output_limit_exceeded));
}

TEST_CASE("DBR1 verifies the restored bytes and rejects damaged rows and runs", "[bwt_rle][archive]")
{
  constexpr std::string_view plain = "babababababababa";
  auto const frame = fixture("periodic.dbr");
  CHECK(bwt_rle::compress(plain) == frame);
  CHECK(std::ranges::equal(bwt_rle::decompress(frame), std::as_bytes(std::span(plain))));
  constexpr auto body = contract::archive_header + contract::frame_header;
  auto damaged = frame;
  damaged.at(body) = std::byte{};// Valid row for the opposite rotation.
  CHECK_THROWS_MATCHES(
    bwt_rle::decompress(damaged), dacoexec::exception, dacoexec::test::error_is(dacoexec::errc::checksum_mismatch));
  damaged.at(body) = std::byte{ plain.size() };
  CHECK_THROWS_MATCHES(
    bwt_rle::decompress(damaged), dacoexec::exception, dacoexec::test::error_is(dacoexec::errc::invalid_payload));
  auto wire = fixture("repeat.dbr");
  wire.resize(wire.size() - contract::frame_header);
  wire.insert(wire.end(), frame.begin() + contract::archive_header, frame.end());
  // Change the final seven-rank repeat to eight, exceeding the remaining space.
  wire.at(wire.size() - contract::frame_header - 2) ^= std::byte{ 1 };
  contract::span_sink sink;
  CHECK_THROWS_MATCHES(bwt_rle::decompress_stream(wire, sink),
    dacoexec::exception,
    dacoexec::test::error_is(dacoexec::errc::invalid_payload));
  CHECK(sink.data_ == bytes(sample_size, byte_a));
  CHECK_THROWS_MATCHES(bwt_rle::decompress(wire, { .max_output_bytes_ = sample_size }),
    dacoexec::exception,
    dacoexec::test::error_is(dacoexec::errc::output_limit_exceeded));
}

TEST_CASE("DBR1 follows the archive contract", "[bwt_rle][archive]")
{
  namespace views = dacoexec::views;
  contract::check_contract(
    contract::facade{ .options_ = bwt_rle::stream_options{},
      .limits_ = bwt_rle::decode_options{},
      .compress_ = [](auto &source, auto options) -> auto { return bwt_rle::compress(source, options); },
      .decompress_ = [](auto &source, auto options) -> auto { return bwt_rle::decompress(source, options); },
      .compress_stream_ = [](auto &source, auto &&sink, auto options) -> auto {
        return bwt_rle::compress_stream(source, sink, options);
      },
      .decompress_stream_ = [](auto &source, auto &&sink, auto options) -> auto {
        return bwt_rle::decompress_stream(source, sink, options);
      },
      .encode_ = views::encode::bwt_rle,
      .decode_ = views::decode::bwt_rle },
    { .empty_ = fixture("empty.dbr"),
      .raw_ = fixture("raw.dbr"),
      .compressed_ = fixture("repeat.dbr"),
      .plain_ = bytes(sample_size, byte_a) });
}

TEST_CASE("DBR1 resets the transforms at full block boundaries", "[bwt_rle][archive]")
{
  for (auto size : { contract::default_block, contract::max_block }) {
    bytes const plain(size + 1, byte_a);
    contract::span_sink encoded;
    auto const stats = dacoexec::bwt_rle::compress_stream(plain, encoded, { .block_size_ = size });
    CHECK(stats.frames_ == 2);
    CHECK(stats.input_bytes_ == plain.size());
    CHECK(stats.output_bytes_ == encoded.data_.size());
    REQUIRE(encoded.data_.size() > (2 * contract::frame_header) + 1);
    auto const last = encoded.data_.size() - (2 * contract::frame_header) - 1;
    CHECK(encoded.data_.at(last) == std::byte{ 0 });
    CHECK(dacoexec::bwt_rle::decompress(encoded.data_) == plain);
  }
}

TEST_CASE("DBR1 views defer input and share a cursor across moves", "[bwt_rle][archive][views]")
{
  namespace views = dacoexec::views;
  std::size_t reads = 0;
  auto const counted = std::views::transform([&](std::byte value) -> std::byte {
    ++reads;
    return value;
  });
  auto encoded = bytes(sample_size, byte_a) | counted | views::encode::bwt_rle();
  auto cursor = encoded.begin();
  CHECK(reads == 0);
  CHECK(*cursor == std::byte{ 'D' });
  auto copy = cursor;
  auto owner = std::move(encoded);
  ++copy;
  CHECK(*cursor == std::byte{ 'B' });
  CHECK(*owner.begin() == std::byte{ 'B' });
  CHECK(reads == 0);
  auto decoded = fixture("repeat.dbr") | counted | views::decode::bwt_rle();
  auto first = decoded.begin();
  CHECK(reads == 0);
  CHECK(*first == byte_a);
  auto moved = std::move(decoded);
  auto shared = first;
  std::ranges::advance(shared, sample_size - 1);
  CHECK(*first == byte_a);
  CHECK(*moved.begin() == byte_a);
  ++first;
  CHECK(shared == moved.end());
}

TEST_CASE("DBR1 checks exact EOF on demand and a failed view stays empty", "[bwt_rle][archive][views]")
{
  namespace views = dacoexec::views;
  auto wire = fixture("repeat.dbr");
  wire.push_back(byte_a);
  auto decoded = wire | views::decode::bwt_rle();
  auto cursor = decoded.begin();
  for (std::size_t index = 0; index < sample_size; ++index) {
    CHECK(*cursor == byte_a);
    ++cursor;
  }
  CHECK_THROWS_MATCHES(
    cursor == decoded.end(), dacoexec::exception, dacoexec::test::error_is(dacoexec::errc::invalid_archive));
  CHECK(decoded.begin() == decoded.end());

  auto throws = wire | std::views::transform([]([[maybe_unused]] std::byte value) -> std::byte {
    throw dacoexec::test::archive::source_failure{};
  });
  auto encoded = throws | views::encode::bwt_rle();
  auto position = encoded.begin();
  std::ranges::advance(position, dacoexec::test::archive::archive_header);
  CHECK_THROWS_AS(*position, dacoexec::test::archive::source_failure);
  CHECK(encoded.begin() == encoded.end());
}
