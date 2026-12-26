#include "archive_contract.hpp"
#include "support/archive_cases.hpp"
#include "support/encode_cases.hpp"
#include "support/native_body.hpp"
#include "support/native_contract.hpp"
#include "support/native_encode.hpp"
#include <algorithm>
#include <catch2/catch_test_macros.hpp>
#include <cstddef>
#include <cstdint>
#include <dacoexec/bwt.hpp>
#include <dacoexec/bwt_rle.hpp>
#include <dacoexec/bwt_rle_decoder.hpp>
#include <dacoexec/detail/bwt_rle/input_frame.hpp>
#include <dacoexec/detail/bwt_rle/pack.hpp>
#include <dacoexec/detail/codec/native_fields.hpp>
#include <dacoexec/detail/codec/step.hpp>
#include <dacoexec/detail/rle/frame.hpp>
#include <dacoexec/detail/rle/packet_reader.hpp>
#include <dacoexec/detail/rle/packets.hpp>
#include <dacoexec/detail/support/endian.hpp>
#include <dacoexec/errc.hpp>
#include <dacoexec/mtf.hpp>
#include <filesystem>
#include <fstream>
#include <ios>
#include <iterator>
#include <span>
#include <string_view>
#include <vector>

namespace {
namespace payload = dacoexec::detail::bwt_rle;
using bytes = std::vector<std::byte>;
constexpr std::size_t row_size = sizeof(std::uint32_t);

auto check_stages(std::span<std::byte const> plain) -> void
{
  bytes column(plain.size());
  auto const row = dacoexec::bwt::transform(plain, column);
  REQUIRE(row.value_if());
  bytes ranks(column.size());
  REQUIRE(dacoexec::mtf::encode(column, ranks).has_value());
  payload::candidate candidate;
  auto const selected = candidate.build(plain);
  REQUIRE(selected.value_if());
  auto const &body = candidate.payload_;
  CHECK((*selected.value_if() == dacoexec::detail::codec::native_kind::compressed) == (body.size() < plain.size()));
  REQUIRE(body.size() > row_size);
  auto const wire = std::span(body);
  CHECK(dacoexec::detail::support::read_u32_le(wire.first<row_size>()) == *row.value_if());
  auto const packets = wire.subspan(row_size);
  bytes encoded;
  REQUIRE(dacoexec::detail::rle::build_packets(ranks, {}, encoded).has_value());
  CHECK(std::ranges::equal(packets, encoded));
  auto const decoded = dacoexec::test::valid_body<dacoexec::detail::rle::packets>(packets, plain.size());
  CHECK(decoded == ranks);
  bytes symbols(decoded.size());
  REQUIRE(dacoexec::mtf::decode(decoded, symbols).has_value());
  CHECK(symbols == column);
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
  };
  for (std::size_t length = 0; length <= row_size; ++length) { reject(bytes(length)); }
  bytes body(row_size);
  body.push_back(std::byte{ run });
  reject(body);
  body.push_back(std::byte{});
  CHECK(dacoexec::test::valid_body<payload::packed_body>(body, size) == bytes(size));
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
  payload::candidate candidate;
  REQUIRE(candidate.build(tie).has_value());
  CHECK(candidate.payload_.size() == tie.size());
  CHECK(dacoexec::test::encode_bytes<bwt_rle::encode_options>(tie) == fixture("tie.dbr"));
  auto const expanded = fixture("expanded.dbr");
  constexpr std::size_t payload_size = 6;
  CHECK(
    dacoexec::test::valid_archive<bwt_rle::decoder>(expanded, { .max_frame_size_ = payload_size }) == bytes{ byte_a });
  auto const header = std::span(expanded).first(contract::archive_header + contract::frame_header);
  CHECK(dacoexec::test::archive_error<bwt_rle::decoder>(header, { .max_frame_size_ = payload_size - 1 })
        == dacoexec::errc::output_limit_exceeded);
}

TEST_CASE("DBR1 verifies the restored bytes and rejects damaged rows and runs", "[bwt_rle][archive]")
{
  constexpr std::string_view plain = "babababababababa";
  auto const frame = fixture("periodic.dbr");
  CHECK(dacoexec::test::encode_bytes<bwt_rle::encode_options>(plain) == frame);
  CHECK(std::ranges::equal(dacoexec::test::valid_archive<bwt_rle::decoder>(frame), std::as_bytes(std::span(plain))));
  constexpr auto body = contract::archive_header + contract::frame_header;
  auto damaged = frame;
  damaged.at(body) = std::byte{};// Valid row for the opposite rotation.
  CHECK(dacoexec::test::archive_error<bwt_rle::decoder>(damaged) == dacoexec::errc::checksum_mismatch);
  damaged.at(body) = std::byte{ plain.size() };
  CHECK(dacoexec::test::archive_error<bwt_rle::decoder>(damaged) == dacoexec::errc::invalid_payload);
  auto wire = fixture("repeat.dbr");
  wire.resize(wire.size() - contract::frame_header);
  wire.insert(wire.end(), frame.begin() + contract::archive_header, frame.end());
  // Change the final seven-rank repeat to eight, exceeding the remaining space.
  wire.at(wire.size() - contract::frame_header - 2) ^= std::byte{ 1 };
  contract::span_sink sink;
  auto const bad = dacoexec::test::read_archive<bwt_rle::decoder>(wire, sink, {});
  REQUIRE(bad.error_if());
  CHECK(bad.error_if()->code_ == dacoexec::errc::invalid_payload);
  CHECK(sink.data_ == bytes(sample_size, byte_a));
  CHECK(dacoexec::test::archive_error<bwt_rle::decoder>(wire, { .max_output_bytes_ = sample_size })
        == dacoexec::errc::output_limit_exceeded);
}

TEST_CASE("DBR1 follows the archive contract", "[bwt_rle][archive]")
{
  contract::known_archives const known{ .empty_ = fixture("empty.dbr"),
    .raw_ = fixture("raw.dbr"),
    .compressed_ = fixture("repeat.dbr"),
    .plain_ = bytes(sample_size, byte_a) };
  dacoexec::test::check_native_contract<bwt_rle::decoder>(known);
  dacoexec::test::check_native_writer<bwt_rle::decoder, bwt_rle::encode_options>(known);
}

TEST_CASE("DBR1 resets the transforms at full block boundaries", "[bwt_rle][archive]")
{
  for (auto size : { contract::default_block, contract::max_block }) {
    bytes const plain(size + 1, byte_a);
    contract::span_sink encoded;
    auto const stats = dacoexec::test::encode_checked(plain, encoded, bwt_rle::encode_options{ .block_size_ = size });
    CHECK(stats.frames_ == 2);
    CHECK(stats.input_bytes_ == plain.size());
    CHECK(stats.output_bytes_ == encoded.data_.size());
    REQUIRE(encoded.data_.size() > (2 * contract::frame_header) + 1);
    auto const last = encoded.data_.size() - (2 * contract::frame_header) - 1;
    CHECK(encoded.data_.at(last) == std::byte{ 0 });
    CHECK(dacoexec::test::valid_archive<bwt_rle::decoder>(encoded.data_) == plain);
  }
}
