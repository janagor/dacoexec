#include "error_test_utils.hpp"
#include <catch2/catch_test_macros.hpp>
#include <cstddef>
#include <cstdint>
#include <dacoexec/detail/io/output_sink.hpp>
#include <dacoexec/detail/lz4/descriptor.hpp>
#include <dacoexec/detail/lz4/stream.hpp>
#include <dacoexec/detail/lz4/xxh32.hpp>
#include <dacoexec/detail/support/endian.hpp>
#include <dacoexec/error.hpp>
#include <iterator>
#include <span>
#include <vector>

namespace {
namespace impl = dacoexec::detail::lz4;
using bytes = std::vector<std::byte>;
using dacoexec::errc;
using dacoexec::exception;
using dacoexec::test::error_is;

auto descriptor_of(std::vector<unsigned char> data) -> impl::descriptor
{
  impl::frame_reader reader(data);
  return impl::read_descriptor(reader);
}
}// namespace

// NOLINTBEGIN(cppcoreguidelines-avoid-magic-numbers,readability-magic-numbers) Independent xxHash vectors and LZ4 wire
// bytes.
TEST_CASE("LZ4 XXH32 digests match upstream across arbitrary splits", "[lz4][frame]")
{
  CHECK(impl::checksum({}) == 0x02cc5d05U);
  bytes data(79);
  for (std::size_t i = 0; i < data.size(); ++i) { data.at(i) = static_cast<std::byte>(i); }
  for (std::size_t i = 0; i <= data.size(); ++i) {
    impl::xxh32 hash;
    hash.update(std::span(data).first(i));
    hash.update({});
    hash.update(std::span(data).subspan(i));
    CHECK(hash.digest() == 0xe4df6b69U);
  }
}

TEST_CASE("LZ4 descriptor checks all FLG and BD fields and optional size", "[lz4][frame]")
{
  CHECK(descriptor_of({ 0x64, 0x40, 0xa7 }).maximum_ == 65536);
  auto const sized = descriptor_of({ 0x48, 0x70, 1, 2, 3, 4, 5, 6, 7, 8, 0xfd });
  CHECK(sized.maximum_ == 4194304);
  CHECK(sized.size_ == 0x0807060504030201ULL);
  for (auto bad : { 0U, 0x30U, 0x41U, 0x80U, 0xc0U }) {
    CHECK_THROWS_MATCHES(
      descriptor_of({ 0x64, static_cast<unsigned char>(bad), 0xa7 }), exception, error_is(errc::invalid_archive));
  }
  CHECK_THROWS_MATCHES(descriptor_of({ 0x84, 0x40 }), exception, error_is(errc::invalid_archive));
  CHECK_THROWS_MATCHES(descriptor_of({ 0x66, 0x40 }), exception, error_is(errc::invalid_archive));
  CHECK_THROWS_MATCHES(descriptor_of({ 0x65, 0x40 }), exception, error_is(errc::unsupported_coder));
  CHECK_THROWS_MATCHES(descriptor_of({ 0x68, 0x40, 1 }), exception, error_is(errc::truncated_input));
  CHECK_THROWS_MATCHES(descriptor_of({ 0x64, 0x40, 0 }), exception, error_is(errc::checksum_mismatch));
}

// NOLINTEND(cppcoreguidelines-avoid-magic-numbers,readability-magic-numbers)

// NOLINTBEGIN(cppcoreguidelines-avoid-magic-numbers,readability-magic-numbers) LZ4 wire bytes, sizes and offsets.
namespace {
using dacoexec::detail::io::iterator_sink;

void append(bytes &wire, std::uint32_t field)
{
  for (auto byte : dacoexec::detail::support::write_u32_le(field)) { wire.push_back(byte); }
}

auto unpack(bytes const &wire, std::uint64_t blocks, std::uint64_t limit = UINT64_MAX) -> bytes
{
  bytes result;
  iterator_sink sink(std::back_inserter(result));
  auto const stats = impl::decode_frames(wire, sink, limit);
  CHECK(stats.frames_ == blocks);
  CHECK(stats.input_bytes_ == wire.size());
  CHECK(stats.output_bytes_ == result.size());
  return result;
}

auto pack(bytes const &plain, std::size_t maximum = 65536) -> bytes
{
  bytes wire;
  iterator_sink sink(std::back_inserter(wire));
  auto const stats = impl::encode_frame(plain, sink, maximum);
  CHECK(stats.input_bytes_ == plain.size());
  CHECK(stats.output_bytes_ == wire.size());
  CHECK(stats.frames_ == (plain.size() + maximum - 1) / maximum);
  return wire;
}

auto header(std::byte flags, std::uint32_t size) -> bytes
{
  bytes wire;
  append(wire, impl::frame_magic);
  wire.push_back(flags | impl::content_size);
  wire.push_back(std::byte{ 0x40 });
  append(wire, size);
  append(wire, 0);
  wire.push_back(impl::header_check(std::span(wire).subspan(4)));
  return wire;
}

auto linked(std::byte flags, std::uint32_t size) -> bytes
{
  auto wire = header(flags | impl::block_check, size);
  append(wire, 0x80000001);
  wire.push_back(std::byte{ 'A' });
  append(wire, impl::checksum(std::span(wire).last(1)));
  append(wire, 0x80000000);
  append(wire, 0x02cc5d05);
  // Match seven bytes at distance one, then five literals.
  append(wire, 9);
  append(wire, 0x50000103);
  wire.insert(wire.end(), 5, std::byte{ 'A' });
  append(wire, impl::checksum(std::span(wire).last(9)));
  append(wire, 0);
  return wire;
}
}// namespace

TEST_CASE("LZ4 frames consume linked history from stored blocks and check sizes and checksums", "[lz4][frame]")
{
  auto wire = linked(impl::version, 13);
  CHECK(unpack(wire, 3, 13) == bytes(13, std::byte{ 'A' }));
  CHECK_THROWS_MATCHES(
    unpack(linked(impl::version | impl::independent, 13), 3), exception, error_is(errc::invalid_payload));
  for (auto size : { 12U, 14U }) {
    CHECK_THROWS_MATCHES(unpack(linked(impl::version, size), 3), exception, error_is(errc::invalid_payload));
  }
  CHECK_THROWS_MATCHES(unpack(wire, 3, 12), exception, error_is(errc::output_limit_exceeded));
  for (auto index : { 20U, 28U, 45U }) {
    auto invalid = wire;
    invalid.at(index) ^= std::byte{ 1 };
    CHECK_THROWS_MATCHES(unpack(invalid, 3), exception, error_is(errc::checksum_mismatch));
  }
  for (std::size_t cut = 0; cut < wire.size(); ++cut) {
    CHECK_THROWS_MATCHES(unpack(bytes(wire.begin(), wire.begin() + static_cast<std::ptrdiff_t>(cut)), 3),
      exception,
      error_is(errc::truncated_input));
  }
}

TEST_CASE("LZ4 frame writer checks all block maxima and emits independent blocks", "[lz4][frame]")
{
  for (auto maximum : impl::maxima) {
    bytes const plain(maximum + 1, std::byte{ 'B' });
    auto const wire = pack(plain, maximum);
    CHECK(wire.at(4) == std::byte{ 0x64 });
    CHECK(wire.at(5) == impl::block_id(maximum));
    CHECK(wire.size() < maximum);
    CHECK(unpack(wire, 2, plain.size()) == plain);
    CHECK_THROWS_MATCHES(unpack(wire, 2, maximum), exception, error_is(errc::output_limit_exceeded));
  }
  CHECK_THROWS_MATCHES(pack({}, 0), exception, error_is(errc::invalid_argument));
  CHECK(unpack(pack({}), 0, 0).empty());
  auto corrupt = pack(bytes(1));
  corrupt.back() ^= std::byte{ 1 };
  CHECK_THROWS_MATCHES(unpack(corrupt, 1), exception, error_is(errc::checksum_mismatch));
  for (auto field : { 65537U, 0x80010001U }) {
    auto invalid = header(impl::version, 0);
    append(invalid, field);
    CHECK_THROWS_MATCHES(unpack(invalid, 1), exception, error_is(errc::invalid_payload));
  }
  auto oversized = header(impl::version, 65537);
  auto const encoded = impl::encode(bytes(65537));
  append(oversized, static_cast<std::uint32_t>(encoded.size()));
  oversized.insert(oversized.end(), encoded.begin(), encoded.end());
  CHECK_THROWS_MATCHES(unpack(oversized, 1), exception, error_is(errc::invalid_payload));
}

TEST_CASE("LZ4 frames reset history and skip only complete length-bounded frames", "[lz4][frame]")
{
  bytes skip;
  append(skip, 0x184d2a5f);
  append(skip, 4);
  append(skip, impl::frame_magic);
  CHECK_THROWS_MATCHES(unpack(skip, 0), exception, error_is(errc::truncated_input));
  auto wire = skip;
  auto const first = pack(bytes(1));
  for (auto const &chunk : { first, skip, pack({}), first, skip }) {
    wire.insert(wire.end(), chunk.begin(), chunk.end());
  }
  CHECK(unpack(wire, 2, 2) == bytes(2));
  CHECK_THROWS_MATCHES(unpack(wire, 2, 1), exception, error_is(errc::output_limit_exceeded));
  wire.pop_back();
  CHECK_THROWS_MATCHES(unpack(wire, 2), exception, error_is(errc::truncated_input));
  wire = first;
  auto const second = linked(impl::version, 12);
  wire.insert(wire.end(), second.begin(), second.begin() + 15);
  wire.insert(wire.end(), second.begin() + 32, second.end());
  CHECK_THROWS_MATCHES(unpack(wire, 2), exception, error_is(errc::invalid_payload));
  wire = first;
  append(wire, 0);
  CHECK_THROWS_MATCHES(unpack(wire, 1), exception, error_is(errc::invalid_payload));
  CHECK_THROWS_MATCHES(unpack(bytes(4), 0), exception, error_is(errc::invalid_archive));
}

// NOLINTEND(cppcoreguidelines-avoid-magic-numbers,readability-magic-numbers)
