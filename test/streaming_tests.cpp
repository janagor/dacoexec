#include "support/archive_cases.hpp"
#include "support/encode_cases.hpp"
#include "support/huffman_frames.hpp"
#include <catch2/catch_message.hpp>
#include <catch2/catch_test_macros.hpp>
#include <dacoexec/detail/codec/count.hpp>
#include <dacoexec/detail/codec/frame_header.hpp>
#include <dacoexec/detail/codec/native_fields.hpp>
#include <dacoexec/detail/huffman/input_frame.hpp>
#include <dacoexec/detail/huffman/types.hpp>
#include <dacoexec/detail/io/output_sink.hpp>
#include <dacoexec/detail/support/byte.hpp>
#include <dacoexec/detail/support/crc32.hpp>
#include <dacoexec/detail/support/endian.hpp>
#include <dacoexec/errc.hpp>
#include <dacoexec/huffman.hpp>
#include <dacoexec/huffman_decoder.hpp>
#include <dacoexec/result.hpp>

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <functional>
#include <ios>
#include <iterator>
#include <limits>
#include <memory>
#include <ostream>
#include <ranges>
#include <span>
#include <sstream>
#include <stdexcept>
#include <streambuf>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace {
using bytes = std::vector<std::byte>;
namespace huffman = dacoexec::detail::huffman;
namespace fields = dacoexec::detail::codec;
using dhf_options = dacoexec::huffman::encode_options;
constexpr std::size_t test_block_size = 1024;

auto compress(bytes const &input, std::size_t block_size = test_block_size) -> bytes
{
  bytes archive;
  dacoexec::detail::io::iterator_sink sink(std::back_inserter(archive));
  auto const statistics = dacoexec::test::encode_checked(input, sink, dhf_options{ .block_size_ = block_size });
  REQUIRE(statistics.input_bytes_ == input.size());
  REQUIRE(statistics.output_bytes_ == archive.size());
  return archive;
}

using dhf_decoder = dacoexec::huffman::decoder;

auto decompress(bytes const &archive) -> bytes
{ return dacoexec::test::valid_archive<dhf_decoder>(archive, { test_block_size * 4 }); }

auto rejection(bytes const &archive, std::uint64_t limit = std::numeric_limits<std::uint64_t>::max()) -> dacoexec::errc
{ return dacoexec::test::archive_error<dhf_decoder>(archive, { test_block_size * 4, limit }); }

auto manual_archive(fields::native_header header,
  bytes const &payload = {},
  huffman::code_length_table const &lengths = {}) -> bytes
{
  bytes archive;
  dacoexec::detail::io::iterator_sink sink(std::back_inserter(archive));
  sink.write(huffman::signature);
  sink.write(fields::encode_frame_header(header));
  if (header.kind_ == fields::native_kind::compressed) {
    for (auto length : lengths) { archive.push_back(static_cast<std::byte>(length)); }
  }
  sink.write(payload);
  sink.write(fields::encode_frame_header(fields::native_header{}));
  return archive;
}
}// namespace

TEST_CASE("DHF1 fixed bytes and IEEE CRC32", "[streaming]")
{
  auto const empty = compress({});
  bytes const golden{ std::byte{ 'D' },
    std::byte{ 'H' },
    std::byte{ 'F' },
    std::byte{ '1' },
    std::byte{ 0 },
    std::byte{ 0 },
    std::byte{ 0 },
    std::byte{ 0 },
    std::byte{ 0xFF },
    std::byte{ 0 },
    std::byte{ 0 },
    std::byte{ 0 },
    std::byte{ 0 },
    std::byte{ 0 },
    std::byte{ 0 },
    std::byte{ 0 },
    std::byte{ 0 },
    std::byte{ 0 },
    std::byte{ 0 },
    std::byte{ 0 },
    std::byte{ 0 } };
  REQUIRE(empty == golden);
  REQUIRE(decompress(golden).empty());
  constexpr std::uint32_t integer = 0x78563412;
  constexpr std::array expected{ std::byte{ 0x12 }, std::byte{ 0x34 }, std::byte{ 0x56 }, std::byte{ 0x78 } };
  REQUIRE(dacoexec::detail::support::write_u32_le(integer) == expected);
  REQUIRE(dacoexec::detail::support::read_u32_le(expected) == integer);
  constexpr std::uint16_t short_integer = 0x3412;
  constexpr std::array short_expected{ std::byte{ 0x12 }, std::byte{ 0x34 } };
  REQUIRE(dacoexec::detail::support::write_u16_le(short_integer) == short_expected);
  REQUIRE(dacoexec::detail::support::read_u16_le(short_expected) == short_integer);
  bytes digits;
  for (char character : std::string_view("123456789")) { digits.push_back(static_cast<std::byte>(character)); }
  REQUIRE(dacoexec::detail::support::crc32(digits) == 0xCBF43926U);
}

TEST_CASE("DHF1 deterministic mixed block round trips", "[streaming]")
{
  for (auto size : { std::size_t{ 0 }, std::size_t{ 1 }, test_block_size, test_block_size + 1, test_block_size * 3 }) {
    bytes input(size, std::byte{ 0 });
    for (std::size_t index = test_block_size; index < std::min(size, test_block_size * 2); ++index) {
      input.at(index) = static_cast<std::byte>(index);
    }
    auto const archive = compress(input);
    REQUIRE(compress(input) == archive);
    REQUIRE(decompress(archive) == input);
    std::size_t frames = 0;
    for (auto header : dacoexec::test::dhf_headers(archive)) {
      auto const expected_kind = frames == 1 || size == 1 ? dacoexec::detail::codec::native_kind::raw
                                                          : dacoexec::detail::codec::native_kind::compressed;
      if (header.uncompressed_size_ == test_block_size) { REQUIRE(header.kind_ == expected_kind); }
      ++frames;
    }
    REQUIRE(frames == (size / test_block_size) + (size % test_block_size != 0 ? 1U : 0U));
  }
}

TEST_CASE("DHF1 independently rejects malformed structure", "[streaming]")
{
  auto const valid = compress(bytes{ std::byte{ 'x' } });
  for (std::size_t length = 0; length < valid.size(); ++length) {
    auto truncated = valid;
    truncated.resize(length);
    REQUIRE(rejection(truncated) == dacoexec::errc::truncated_archive);
  }
  for (auto offset : { std::size_t{ 0 },
         std::size_t{ 4 },
         std::size_t{ 6 },
         fields::native_archive_size,
         fields::native_archive_size + fields::crc_field_offset }) {
    auto corrupt = valid;
    constexpr auto corruption_mask = std::byte{ 0x40 };
    corrupt.at(offset) ^= corruption_mask;
    auto const expected = offset < fields::native_archive_size    ? dacoexec::errc::invalid_archive
                          : offset == fields::native_archive_size ? dacoexec::errc::invalid_frame
                                                                  : dacoexec::errc::checksum_mismatch;
    REQUIRE(rejection(corrupt) == expected);
  }
  auto trailing = valid;
  trailing.push_back(std::byte{ 0 });
  REQUIRE(rejection(trailing) == dacoexec::errc::invalid_archive);
  auto end = compress({});
  end.at(fields::native_archive_size + fields::size_field_offset) = std::byte{ 1 };
  REQUIRE(rejection(end) == dacoexec::errc::invalid_frame);
  auto mismatch = valid;
  mismatch.at(fields::native_archive_size + fields::payload_field_offset) = std::byte{ 2 };
  REQUIRE(rejection(mismatch) == dacoexec::errc::invalid_frame);
  auto oversized = valid;
  auto const enormous = dacoexec::detail::support::write_u32_le(std::numeric_limits<std::uint32_t>::max());
  std::ranges::copy(enormous,
    oversized.begin() + static_cast<std::ptrdiff_t>(fields::native_archive_size + fields::payload_field_offset));
  REQUIRE(rejection(oversized) == dacoexec::errc::invalid_frame);
  REQUIRE(rejection(valid, 0) == dacoexec::errc::output_limit_exceeded);
  auto zero = valid;
  zero.at(fields::native_archive_size + fields::size_field_offset) = std::byte{ 0 };
  REQUIRE(rejection(zero) == dacoexec::errc::invalid_frame);
}

TEST_CASE("DHF1 Huffman validation and inferred padding", "[streaming]")
{
  bytes const input(test_block_size + 1, std::byte{ 'a' });
  auto const valid = compress(input, input.size());
  REQUIRE(decompress(valid) == input);
  constexpr auto payload_offset =
    fields::native_archive_size + fields::frame_header_size + dacoexec::detail::model::alphabet_size;
  auto padding = valid;
  auto const payload_size =
    (input.size() + dacoexec::detail::support::bits_per_byte - 1U) / dacoexec::detail::support::bits_per_byte;
  padding.at(payload_offset + payload_size - 1) |= std::byte{ 1 };
  REQUIRE(rejection(padding) == dacoexec::errc::invalid_payload);
  auto extra = valid;
  extra.insert(extra.begin() + static_cast<std::ptrdiff_t>(payload_offset + payload_size), std::byte{ 0 });
  auto const enlarged = dacoexec::detail::support::write_u32_le(static_cast<std::uint32_t>(payload_size + 1));
  std::ranges::copy(
    enlarged, extra.begin() + static_cast<std::ptrdiff_t>(fields::native_archive_size + fields::payload_field_offset));
  REQUIRE(rejection(extra) == dacoexec::errc::invalid_payload);
  huffman::code_length_table lengths{};
  lengths.at(0) = 1;
  lengths.at(1) = 1;
  lengths.at(2) = 1;
  REQUIRE(rejection(manual_archive(
            { .kind_ = fields::native_kind::compressed, .uncompressed_size_ = 1, .payload_size_ = 1, .crc32_ = 0 },
            { std::byte{ 0 } },
            lengths))
          == dacoexec::errc::invalid_frame);
  lengths.fill(0);
  lengths.at(0) = 2;
  lengths.at(1) = 2;
  REQUIRE(rejection(manual_archive(
            { .kind_ = fields::native_kind::compressed, .uncompressed_size_ = 1, .payload_size_ = 1, .crc32_ = 0 },
            { std::byte{ 0 } },
            lengths))
          == dacoexec::errc::invalid_frame);
  // Complete tree: 0, 10, 11. Nine declared symbols cannot fit one byte.
  lengths.at(0) = 1;
  lengths.at(2) = 2;
  REQUIRE(rejection(manual_archive(
            { .kind_ = fields::native_kind::compressed, .uncompressed_size_ = 8, .payload_size_ = 1, .crc32_ = 0 },
            { std::byte{ 1 } },
            lengths))
          == dacoexec::errc::invalid_payload);
  REQUIRE(rejection(manual_archive(
            { .kind_ = fields::native_kind::compressed, .uncompressed_size_ = 9, .payload_size_ = 1, .crc32_ = 0 },
            { std::byte{ 0 } },
            lengths))
          == dacoexec::errc::invalid_payload);
}

TEST_CASE("DHF1 stops on sink failures and writes incrementally", "[streaming]")
{
  std::size_t consumed = 0;
  auto source =
    std::views::iota(std::size_t{ 0 }, test_block_size * 3) | std::views::transform([&consumed](auto) -> std::byte {
      ++consumed;
      return std::byte{ 0 };
    });

  struct sink_type
  {
    std::reference_wrapper<std::size_t> consumed_;
    std::size_t calls_ = 0;

    auto write([[maybe_unused]] std::span<std::byte const> bytes) -> void
    {
      ++calls_;
      if (calls_ == 2) {
        REQUIRE(consumed_.get() == test_block_size);
        throw std::logic_error("sink failure");
      }
    }
  } sink{ .consumed_ = std::ref(consumed) };

  REQUIRE_THROWS_AS(
    dacoexec::test::write_stream(source, sink, dhf_options{ .block_size_ = test_block_size }), std::logic_error);
  REQUIRE(consumed == test_block_size);
  std::uint64_t total = std::numeric_limits<std::uint64_t>::max();
  auto const overflow = fields::advance_count(total, 1, dacoexec::field::output);
  REQUIRE(overflow.error_if());
  REQUIRE(overflow.error_if()->code_ == dacoexec::errc::numeric_overflow);
}

TEST_CASE("DHF1 independently authored binary fixtures", "[streaming]")
{
  for (auto const *name : { "dhf1-empty", "dhf1-one-byte" }) {
    auto const path = std::filesystem::path(DACOEXEC_FIXTURE_DIR) / (std::string(name) + ".dhf");
    std::ifstream file(path, std::ios::binary);
    REQUIRE(file.good());
    bytes fixture;
    for (auto cursor = std::istreambuf_iterator<char>(file); cursor != std::istreambuf_iterator<char>(); ++cursor) {
      fixture.push_back(static_cast<std::byte>(static_cast<unsigned char>(*cursor)));
    }
    auto const original = std::string_view(name) == "dhf1-empty" ? bytes{} : bytes{ std::byte{ 'x' } };
    REQUIRE(compress(original) == fixture);
    REQUIRE(decompress(fixture) == original);
  }
}

TEST_CASE("DHF1 accepts move-only nonsized single-pass sources", "[streaming]")
{
  class source_type : public std::ranges::view_interface<source_type>
  {
  public:
    explicit source_type(std::string data)
      : stream_(std::make_unique<std::istringstream>(std::move(data))), view_(*stream_)
    { *stream_ >> std::noskipws; }

    source_type(source_type &&) noexcept = default;
    auto operator=(source_type &&) noexcept -> source_type & = default;
    source_type(source_type const &) = delete;
    auto operator=(source_type const &) -> source_type & = delete;
    ~source_type() = default;

    auto begin() -> decltype(std::declval<std::ranges::istream_view<char> &>().begin()) { return view_.begin(); }

    [[nodiscard]] static auto end() -> std::default_sentinel_t { return {}; }

  private:
    std::unique_ptr<std::istringstream> stream_;
    std::ranges::istream_view<char> view_;
  };

  bytes archive;
  dacoexec::detail::io::iterator_sink archive_sink(std::back_inserter(archive));
  std::string const original(test_block_size + 1, 'x');
  auto text = source_type(original);
  auto const encoded =
    dacoexec::test::encode_checked(text, archive_sink, dhf_options{ .block_size_ = test_block_size });
  REQUIRE(encoded.input_bytes_ == original.size());
  std::string encoded_string;
  for (auto byte : archive) { encoded_string.push_back(static_cast<char>(std::to_integer<unsigned char>(byte))); }
  bytes output;
  dacoexec::detail::io::iterator_sink output_sink(std::back_inserter(output));
  auto source = source_type(std::move(encoded_string));
  auto const decoded =
    dacoexec::test::checked_stats(dacoexec::test::read_archive<dhf_decoder>(source, output_sink, { test_block_size }));
  REQUIRE(decoded.output_bytes_ == original.size());
  REQUIRE(output == bytes(original.size(), std::byte{ 'x' }));
}

TEST_CASE("DHF1 discards a failed later frame without writing it", "[streaming]")
{
  auto archive = compress(bytes(test_block_size * 2, std::byte{ 'x' }));
  auto const first = dacoexec::test::dhf_headers(archive).front();
  auto const second_offset = fields::native_archive_size + fields::frame_header_size
                             + dacoexec::detail::model::alphabet_size + first.payload_size_;
  archive.at(second_offset + fields::crc_field_offset) ^= std::byte{ 1 };
  bytes output;
  dacoexec::detail::io::iterator_sink sink(std::back_inserter(output));
  auto const status = dacoexec::test::read_archive<dhf_decoder>(archive, sink, { test_block_size });
  REQUIRE(status.error_if());
  CHECK(status.error_if()->code_ == dacoexec::errc::checksum_mismatch);
  REQUIRE(output == bytes(test_block_size, std::byte{ 'x' }));
}

TEST_CASE("DHF1 ostream sink reports stream errors", "[streaming]")
{
  std::ostringstream stream;
  dacoexec::detail::io::ostream_sink sink(stream);
  stream.setstate(std::ios::badbit);
  std::array const data{ std::byte{ 0 } };
  auto const status = sink.write(data);
  REQUIRE(status.error_if());
  CHECK(*status.error_if() == dacoexec::failure{ dacoexec::errc::io_error, dacoexec::field::output });
  auto const wire = compress(bytes(test_block_size, std::byte{ 7 }));
  auto const read = dacoexec::test::read_archive<dhf_decoder>(wire, stream, { .max_frame_size_ = test_block_size });
  REQUIRE(read.error_if());
  CHECK(*read.error_if() == *status.error_if());

  std::stringstream at_eof("7");
  int value = 0;
  at_eof >> value;
  REQUIRE(value == 7);
  REQUIRE(at_eof.rdstate() == std::ios::eofbit);
  dacoexec::detail::io::ostream_sink eof_sink(at_eof);
  auto const skipped = eof_sink.write(data);
  REQUIRE(skipped.error_if());
  CHECK(*skipped.error_if() == *status.error_if());
  CHECK(at_eof.str() == "7");

  struct rejecting_buffer final : std::streambuf
  {
  protected:
    auto xsputn(char const * /*data*/, std::streamsize /*size*/) -> std::streamsize override { return 0; }
  } buffer;

  std::ostream stream_with_exceptions(&buffer);
  stream_with_exceptions.exceptions(std::ios::badbit);
  REQUIRE(stream_with_exceptions.good());
  dacoexec::detail::io::ostream_sink throwing(stream_with_exceptions);
  REQUIRE_THROWS_AS(throwing.write(data), std::ios_base::failure);
  CHECK(stream_with_exceptions.bad());
}

TEST_CASE("DHF1 enforces configured limits before publishing frames", "[streaming]")
{
  auto const archive = compress(bytes(test_block_size, std::byte{ 0 }));
  REQUIRE(dacoexec::test::archive_error<dhf_decoder>(archive, { test_block_size - 1 })
          == dacoexec::errc::output_limit_exceeded);
  bytes output;
  dacoexec::detail::io::iterator_sink sink(std::back_inserter(output));
  for (auto size : { std::size_t{ 0 }, fields::native_max_frame + 1 }) {
    auto const rejected = dacoexec::test::write_stream(bytes{}, sink, dhf_options{ .block_size_ = size });
    REQUIRE(rejected.error_if());
    CHECK(rejected.error_if()->code_ == dacoexec::errc::invalid_argument);
    REQUIRE(output.empty());
  }
  auto const multiple = compress(bytes(test_block_size * 2, std::byte{ 0 }));
  auto const status = dacoexec::test::read_archive<dhf_decoder>(multiple, sink, { test_block_size, test_block_size });
  REQUIRE(status.error_if());
  CHECK(status.error_if()->code_ == dacoexec::errc::output_limit_exceeded);
  REQUIRE(output == bytes(test_block_size, std::byte{ 0 }));
}

TEST_CASE("DHF1 explicitly rejects unsupported kinds and codebooks", "[streaming]")
{
  auto unknown = compress(bytes{ std::byte{ 'x' } });
  constexpr auto unknown_kind = std::byte{ 0x7F };
  unknown.at(fields::native_archive_size) = unknown_kind;
  SECTION("unknown kind") { REQUIRE(rejection(unknown) == dacoexec::errc::invalid_frame); }

  huffman::code_length_table lengths{};
  auto const empty_book = manual_archive(
    { .kind_ = fields::native_kind::compressed, .uncompressed_size_ = 1, .payload_size_ = 1, .crc32_ = 0 },
    { std::byte{ 0 } },
    lengths);
  SECTION("all-zero codebook") { REQUIRE(rejection(empty_book) == dacoexec::errc::invalid_frame); }

  lengths.front() = static_cast<std::uint8_t>(huffman::max_canonical_bits + 1U);
  auto const too_long = manual_archive(
    { .kind_ = fields::native_kind::compressed, .uncompressed_size_ = 1, .payload_size_ = 1, .crc32_ = 0 },
    { std::byte{ 0 } },
    lengths);
  SECTION("code length above supported width") { REQUIRE(rejection(too_long) == dacoexec::errc::invalid_frame); }

  SECTION("each malformed frame immediately after a valid frame")
  {
    for (auto const &malformed : { unknown, empty_book, too_long }) {
      auto archive = compress(bytes{ std::byte{ 'x' } });
      archive.resize(archive.size() - fields::frame_header_size);
      archive.insert(
        archive.end(), malformed.begin() + static_cast<std::ptrdiff_t>(fields::native_archive_size), malformed.end());
      bytes output;
      dacoexec::detail::io::iterator_sink sink(std::back_inserter(output));
      auto const status = dacoexec::test::read_archive<dhf_decoder>(archive, sink, { test_block_size });
      REQUIRE(status.error_if());
      CHECK(status.error_if()->code_ == dacoexec::errc::invalid_frame);
      REQUIRE(output == bytes{ std::byte{ 'x' } });
    }
  }
}

TEST_CASE("DHF1 propagates source failure at every archive boundary", "[streaming][hardening]")
{
  struct source_failure : std::runtime_error
  {
    source_failure() : std::runtime_error("injected source failure") {}
  };

  constexpr std::size_t input_size = test_block_size + 1;
  auto const archive = compress(bytes(input_size, std::byte{ 'a' }));
  for (std::size_t boundary = 0; boundary < archive.size(); ++boundary) {
    CAPTURE(boundary);
    std::size_t reads = 0;
    auto source =
      std::views::iota(std::size_t{ 0 }, archive.size()) | std::views::transform([&](std::size_t index) -> std::byte {
        if (index == boundary) { throw source_failure{}; }
        ++reads;
        return archive.at(index);
      });
    bytes output;
    dacoexec::detail::io::iterator_sink sink{ std::back_inserter(output) };
    REQUIRE_THROWS_AS(dacoexec::test::read_archive<dhf_decoder>(source, sink, { test_block_size }), source_failure);
    REQUIRE(reads == boundary);
  }
}
