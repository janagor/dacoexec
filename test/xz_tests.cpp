#include "cmake/strict/lzma2_cases.hpp"
#include "cmake/strict/xz_cases.hpp"
#include "support/lzma2_schedules.hpp"
#include "support/stream_tests.hpp"
#include "support/xz_schedules.hpp"
#include <algorithm>
#include <array>
#include <catch2/catch_test_macros.hpp>
#include <cstddef>
#include <cstdint>
#include <dacoexec/decoder.hpp>
#include <dacoexec/detail/support/crc32.hpp>
#include <dacoexec/detail/support/crc64.hpp>
#include <dacoexec/detail/support/endian.hpp>
#include <dacoexec/detail/xz/body.hpp>
#include <dacoexec/encoder.hpp>
#include <dacoexec/errc.hpp>
#include <dacoexec/lzma2.hpp>
#include <dacoexec/result.hpp>
#include <dacoexec/xz.hpp>
#include <limits>
#include <span>
#include <stop_token>
#include <vector>

namespace {
namespace raw = dacoexec::lzma2;
namespace xz = dacoexec::xz;
namespace wire = dacoexec::detail::xz;
namespace support = dacoexec::detail::support;
namespace test = dacoexec::test;
using test::stream::source;
using test::stream::sink;
using test::stream::bytes;
using test::stream::buffer;
using dacoexec::errc;
using dacoexec::field;
using dacoexec::failure;
using dacoexec::step_status;

// NOLINTBEGIN(cppcoreguidelines-avoid-magic-numbers,readability-magic-numbers) Fixture offsets and wire values.
constexpr raw::limits raw_limits{ .dictionary_size_ = 4096 };
constexpr xz::limits xz_limits{ .max_records_ = 16, .max_dictionary_bytes_ = 4096 };

auto diagnostic(test::stream::observation const &seen) -> failure
{
  if (seen.failure_) { return *seen.failure_; }
  FAIL("Unexpected stream success");
}

auto unpack(bytes input, raw::limits limits = raw_limits, std::size_t split = 0) -> test::stream::observation
{ return test::stream::observe<raw::decoder>(input, limits, split); }

auto decode(bytes input, xz::limits limits = xz_limits, std::size_t split = 0) -> test::stream::observation
{ return test::stream::observe<xz::decoder>(input, limits, split); }

auto pack(bytes input, auto options) -> buffer
{
  source read{ .input_ = input, .page_ = 3, .separate_ = true };
  sink write{};
  auto const result = encode(read, write, options);
  REQUIRE(result.has_value());
  auto const stats = *result.value_if();
  REQUIRE(stats.status_ == dacoexec::encode_status::complete);
  REQUIRE(stats.frames_ == 1);
  REQUIRE(stats.input_bytes_ == input.size());
  REQUIRE(stats.output_bytes_ == write.output_.size());
  REQUIRE(stats.blocks_ == (input.size() + options.block_size_ - 1) / options.block_size_);
  return write.output_;
}

void repair(std::span<std::byte> file, bytes covered, std::size_t checksum)
{
  auto const crc = support::crc32(covered);
  std::ranges::copy(support::write_u32_le(crc), file.subspan(checksum).begin());
}

TEST_CASE("LZMA2 and XZ unaligned scratch, empty streams, truncations and every split", "[lzma2][xz]")
{
  REQUIRE(test::lzma2_checks() == 0);
  REQUIRE(test::xz_checks() == 0);
  auto chunk = test::lzma2_fixture();
  auto frame = test::xz_fixture();
  REQUIRE(test::check_lzma2_input(chunk));
  REQUIRE(test::check_xz_input(frame));
  auto const raw_empty = pack({}, raw::encode_options{});
  REQUIRE(raw_empty == buffer{ std::byte{} });
  REQUIRE(unpack(raw_empty).progress_.complete_);
  auto const empty = pack({}, xz::encode_options{ .max_records_ = 0 });
  REQUIRE(empty.size() == 32);
  auto empty_limits = xz_limits;
  empty_limits.max_records_ = 0;
  REQUIRE(decode(empty, empty_limits).progress_.complete_);
  for (std::size_t end = 0; end < chunk.size(); ++end) {
    REQUIRE(diagnostic(unpack(bytes(chunk).first(end))) == failure{ errc::truncated_input, field::input, end * 8 });
  }
  for (std::size_t end = 0; end < frame.size(); ++end) {
    REQUIRE(diagnostic(decode(bytes(frame).first(end))) == failure{ errc::truncated_input, field::input, end * 8 });
  }
  for (bool const invalid : { false, true }) {
    if (invalid) {
      chunk.at(22) ^= std::byte{ 1 };
      frame.at(33) ^= std::byte{ 1 };
    }
    auto const first = unpack(chunk);
    auto const second = decode(frame);
    REQUIRE(first.progress_.complete_ != invalid);
    REQUIRE(second.progress_.complete_ != invalid);
    REQUIRE(second.progress_.verified_bytes_ == (invalid ? 0U : 3U));
    if (invalid) {
      REQUIRE(diagnostic(first) == failure{ errc::invalid_payload, field::entropy_state });
      REQUIRE(diagnostic(second) == failure{ errc::checksum_mismatch, field::checksum, 256 });
    }
    for (std::size_t split = 0; split <= chunk.size(); ++split) { REQUIRE(unpack(chunk, raw_limits, split) == first); }
    for (std::size_t split = 0; split <= frame.size(); ++split) { REQUIRE(decode(frame, xz_limits, split) == second); }
  }
}

TEST_CASE("LZMA2 dictionary, properties and state reset transitions are independent", "[lzma2]")
{
  constexpr std::size_t size = 64;
  buffer plain(size * 5, std::byte{ 'A' });
  for (unsigned i = 0; i < size; ++i) {
    plain.at(i) = static_cast<std::byte>(i);
    plain.at((size * 3) + i) = static_cast<std::byte>(i + 128);
  }
  for (auto reset : { raw::reset_policy::solid, raw::reset_policy::reset_state, raw::reset_policy::independent }) {
    auto const data = pack(
      plain, raw::encode_options{ .block_size_ = size, .properties_ = { .dictionary_size_ = 4096 }, .reset_ = reset });
    REQUIRE(unpack(data).data_ == plain);
    REQUIRE(unpack(data).progress_.blocks_ == 5);
    REQUIRE(test::check_lzma2_input(data));
    auto const independent = reset == raw::reset_policy::independent;
    auto const initial = independent ? 0xe0U : 0xc0U;
    auto const continued = reset == raw::reset_policy::solid ? 0x80U : 0xa0U;
    auto const repeated = independent ? 0xe0U : continued;
    std::array const controls{ 1U, initial, repeated, independent ? 1U : 2U, independent ? 0xe0U : 0xa0U };
    std::size_t offset = 0;
    for (auto control : controls) {
      REQUIRE(std::to_integer<unsigned>(data.at(offset)) == control);
      if (control < 3) {
        offset += size + 3;
        continue;
      }
      auto const packed =
        1U + (std::to_integer<unsigned>(data.at(offset + 3)) << 8U) + std::to_integer<unsigned>(data.at(offset + 4));
      auto damaged = data;
      if (control == 0xc0) {
        damaged.at(offset) = std::byte{ 0x80 };
        REQUIRE(diagnostic(unpack(damaged)) == failure{ errc::invalid_payload, field::block_type, offset * 8 });
      }
      offset += packed + (control >= 0xc0 ? 6U : 5U);
    }
    REQUIRE(offset + 1 == data.size());
  }
  // Insert a stored chunk between two compressed chunks. The first
  // match state remains live, and the 16 extra As preserve the contexts.
  auto const compressed = pack(buffer(128, std::byte{ 'A' }), raw::encode_options{ .block_size_ = 64 });
  auto const first =
    7U + (std::to_integer<unsigned>(compressed.at(3)) << 8U) + std::to_integer<unsigned>(compressed.at(4));
  REQUIRE(compressed.at(first) == std::byte{ 0x80 });
  auto const prefix = bytes(compressed).first(first);
  auto const suffix = bytes(compressed).subspan(first);
  buffer mixed(prefix.begin(), prefix.end());
  mixed.insert(mixed.end(), { std::byte{ 2 }, std::byte{}, std::byte{ 15 } });
  mixed.insert(mixed.end(), 16, std::byte{ 'A' });
  mixed.insert(mixed.end(), suffix.begin(), suffix.end());
  auto const seen = unpack(mixed);
  REQUIRE(seen.progress_.complete_);
  REQUIRE(seen.data_ == buffer(144, std::byte{ 'A' }));
  REQUIRE(test::check_lzma2_input(mixed));
  mixed.at(first) = std::byte{ 1 };
  REQUIRE(diagnostic(unpack(mixed)).field_ == field::block_type);
  for (unsigned control = 2; control < 0xe0; ++control) {
    std::array const bad{ static_cast<std::byte>(control) };
    REQUIRE(diagnostic(unpack(bad)) == failure{ errc::invalid_payload, field::block_type, 0 });
  }
  auto const stored = buffer{ std::byte{ 1 },
    std::byte{},
    std::byte{},
    std::byte{ 'a' },
    std::byte{ 2 },
    std::byte{},
    std::byte{},
    std::byte{ 'b' },
    std::byte{} };
  REQUIRE(unpack(stored).data_ == buffer{ std::byte{ 'a' }, std::byte{ 'b' } });
}

TEST_CASE("LZMA2 exact packed boundary, plain count, properties and final control", "[lzma2]")
{
  auto const original = test::lzma2_fixture();
  for (auto packed : { 3U, 15U, 17U }) {
    auto damaged = original;
    damaged.at(4) = static_cast<std::byte>(packed);
    auto const result = unpack(damaged);
    REQUIRE(diagnostic(result) == failure{ errc::invalid_payload, field::payload_size, 24 });
    REQUIRE(result.progress_.input_bytes_ <= 23);
    for (std::size_t split = 0; split <= damaged.size(); ++split) {
      REQUIRE(unpack(damaged, raw_limits, split) == result);
    }
  }
  auto damaged = original;
  damaged.at(2) = std::byte{ 0xe6 };
  REQUIRE(diagnostic(unpack(damaged)) == failure{ errc::invalid_payload, field::plain_size, 8 });
  damaged = original;
  damaged.at(5) = std::byte{ 5 };
  REQUIRE(diagnostic(unpack(damaged)) == failure{ errc::invalid_payload, field::flags, 40 });
  damaged = original;
  damaged.at(6) = std::byte{ 1 };
  REQUIRE(diagnostic(unpack(damaged)) == failure{ errc::invalid_payload, field::entropy_state, 48 });
  buffer suffix(original.begin(), original.end());
  suffix.push_back(std::byte{});
  REQUIRE(diagnostic(unpack(suffix)) == failure{ errc::invalid_payload, field::end_of_stream, 192 });
  auto limits = raw_limits;
  limits.max_chunks_ = 1;
  limits.max_input_bytes_ = 24;
  limits.max_output_bytes_ = 1000;
  REQUIRE(unpack(original, limits).progress_.complete_);
  limits.max_output_bytes_ = 999;
  REQUIRE(diagnostic(unpack(original, limits)).code_ == errc::output_limit_exceeded);
  limits.max_output_bytes_ = 1000;
  limits.max_input_bytes_ = 23;
  REQUIRE(diagnostic(unpack(original, limits)).code_ == errc::input_limit_exceeded);
  limits.max_chunks_ = 0;
  REQUIRE(diagnostic(unpack(original, limits)).field_ == field::block_count);
  limits.dictionary_size_ = 4095;
  REQUIRE(raw::decoder::workspace_size(limits) == 0);
}

TEST_CASE("XZ canonical VLI, dictionary exponent and reflected CRC64", "[xz]")
{
  constexpr std::array check{ '1', '2', '3', '4', '5', '6', '7', '8', '9' };
  auto const data = std::as_bytes(std::span(check));
  REQUIRE(support::extend_crc64_xz(0, {}) == 0);
  for (std::size_t split = 0; split <= data.size(); ++split) {
    auto const before = support::extend_crc64_xz(0, data.first(split));
    REQUIRE(support::extend_crc64_xz(before, data.subspan(split)) == 0x995dc9bbdf1939faULL);
  }
  for (auto count : std::array<std::uint64_t, 7>{ 0, 1, 127, 128, 16383, 16384, wire::max_vli }) {
    buffer encoded;
    wire::vli(encoded, count);
    wire::integer number;
    for (std::size_t index = 0; index < encoded.size(); ++index) {
      auto const ready = number.push(encoded.at(index), index * 8);
      REQUIRE(ready.has_value());
      REQUIRE(*ready.value_if() == (index + 1 == encoded.size()));
    }
    REQUIRE(number.value_ == count);
  }
  wire::integer overlong;
  REQUIRE(overlong.push(std::byte{ 0x80 }, 24).has_value());
  REQUIRE(*overlong.push(std::byte{}, 32).error_if() == failure{ errc::invalid_frame, field::integer, 24 });
  wire::integer too_wide;
  for (std::uint64_t i = 0; i < 8; ++i) { REQUIRE(too_wide.push(std::byte{ 0xff }, i * 8).has_value()); }
  REQUIRE_FALSE(too_wide.push(std::byte{ 0x80 }, 64).has_value());
  namespace props = dacoexec::detail::lzma2;
  REQUIRE(props::dictionary_size(0) == 4096);
  REQUIRE(props::dictionary_size(1) == 6144);
  REQUIRE(props::dictionary_size(40) == std::numeric_limits<std::uint32_t>::max());
  REQUIRE(props::dictionary_size(41) == 0);
  for (unsigned property = 0; property <= 40; ++property) {
    REQUIRE(props::dictionary_property(props::dictionary_size(property)) == static_cast<std::byte>(property));
  }
}

TEST_CASE("XZ checks structural fields independently of CRC protection", "[xz]")
{
  auto const original = test::xz_fixture();
  auto rejected = [&](auto const &data, field item, std::size_t offset, errc code = errc::invalid_frame) -> void {
    auto const result = decode(data);
    REQUIRE(diagnostic(result) == failure{ code, item, offset * 8 });
    for (std::size_t split = 0; split <= data.size(); ++split) { REQUIRE(decode(data, xz_limits, split) == result); }
  };
  for (auto offset : { 8U, 20U, 32U, 44U, 48U }) {
    auto data = original;
    data.at(offset) ^= std::byte{ 1 };
    rejected(data, field::checksum, offset, errc::checksum_mismatch);
  }
  auto data = original;
  data.at(7) = std::byte{ 10 };
  repair(data, bytes(data).subspan(6, 2), 8);
  rejected(data, field::checksum, 7, errc::unsupported_coder);
  data = original;
  data.at(16) = std::byte{ 41 };
  repair(data, bytes(data).subspan(12, 8), 20);
  rejected(data, field::dictionary, 16);
  data = original;
  data.at(17) = std::byte{ 1 };
  repair(data, bytes(data).subspan(12, 8), 20);
  rejected(data, field::padding, 17);
  data = original;
  data.at(31) = std::byte{ 1 };
  rejected(data, field::padding, 31);
  data = original;
  data.at(24) = std::byte{ 2 };
  rejected(data, field::block_type, 24, errc::invalid_payload);
  for (unsigned offset = 41; offset <= 43; ++offset) {
    data = original;
    data.at(offset) ^= std::byte{ 1 };
    repair(data, bytes(data).subspan(40, 4), 44);
    constexpr std::array part{ field::block_count, field::payload_size, field::plain_size };
    rejected(data, part.at(offset - 41), offset);
  }
  data = original;
  data.at(52) ^= std::byte{ 1 };
  repair(data, bytes(data).subspan(52, 6), 48);
  rejected(data, field::payload_size, 52);
  data = original;
  data.at(57) ^= std::byte{ 1 };
  repair(data, bytes(data).subspan(52, 6), 48);
  rejected(data, field::flags, 56);
  data = original;
  data.back() = std::byte{};
  rejected(data, field::signature, 58);
}

TEST_CASE("XZ nested decoder observes both declared extents before taking a suffix", "[xz]")
{
  auto data = test::xz_fixture();
  // Replace two padding bytes with explicit VLI payload and plain sizes.
  data.at(13) = std::byte{ 0xc0 };
  data.at(14) = std::byte{ 7 };
  data.at(15) = std::byte{ 3 };
  data.at(16) = std::byte{ 0x21 };
  data.at(17) = std::byte{ 1 };
  repair(data, bytes(data).subspan(12, 8), 20);
  REQUIRE(decode(data).progress_.complete_);
  for (auto length : { 0U, 6U, 8U }) {
    auto damaged = data;
    damaged.at(14) = static_cast<std::byte>(length);
    repair(damaged, bytes(damaged).subspan(12, 8), 20);
    auto const result = decode(damaged);
    REQUIRE(diagnostic(result) == failure{ errc::invalid_frame, field::payload_size, 112 });
    REQUIRE(result.progress_.input_bytes_ <= 24 + length);
    REQUIRE(result.progress_.input_bytes_ <= 31);
    REQUIRE(test::check_xz_input(damaged));
  }
  for (auto length : { 2U, 4U }) {
    auto damaged = data;
    damaged.at(15) = static_cast<std::byte>(length);
    repair(damaged, bytes(damaged).subspan(12, 8), 20);
    auto const result = decode(damaged);
    REQUIRE(diagnostic(result) == failure{ errc::invalid_frame, field::plain_size, 120 });
    REQUIRE(result.progress_.reserved_bytes_ <= length);
  }
  auto const frame = test::xz_fixture();
  xz::decoder decoder;
  std::array<std::byte, xz::decoder::workspace_size(xz_limits)> storage{};
  REQUIRE(decoder.reset(xz_limits, storage).has_value());
  auto const paused = decoder.step(frame, true, {}, 256);
  REQUIRE(*paused.value_if() == step_status::need_output);
  REQUIRE(decoder.progress().decoded_bytes_ == 3);
  REQUIRE(decoder.progress().delivered_bytes_ == 0);
  REQUIRE(decoder.progress().verified_bytes_ == 0);
  REQUIRE(*decoder.cancel().value_if() == step_status::cancelled);
  REQUIRE(decoder.reset(xz_limits, storage).has_value());
}

TEST_CASE("XZ whole-file plain size has a 63-bit ceiling", "[xz]")
{
  std::array<std::byte, raw::decoder::workspace_size(raw_limits)> scratch{};
  for (std::uint64_t size : { 1U, 2U }) {
    wire::body block;
    block.info_.dictionary_ = 4096;
    block.info_.plain_.size_ = size;
    dacoexec::decode_progress const progress{ .decoded_bytes_ = wire::max_vli - 1 };
    auto const started = block.start(xz::check::crc64, xz_limits, scratch, progress);
    REQUIRE(started.has_value() == (size == 1));
  }
}

TEST_CASE("XZ cumulative limits include concatenation, stream padding and a damaged last stream", "[xz]")
{
  auto const frame = test::xz_fixture();
  buffer data(frame.begin(), frame.end());
  data.insert(data.end(), 8, std::byte{});
  data.insert(data.end(), frame.begin(), frame.end());
  data.insert(data.end(), 4, std::byte{});
  xz::limits const exact{ .max_output_bytes_ = 6,
    .max_input_bytes_ = data.size(),
    .max_metadata_bytes_ = data.size() - 14,
    .max_chunks_ = 2,
    .max_streams_ = 2,
    .max_records_ = 2,
    .max_dictionary_bytes_ = 4096 };
  auto const result = decode(data, exact);
  REQUIRE(result.progress_.complete_);
  REQUIRE(result.progress_.frames_ == 2);
  REQUIRE(result.progress_.blocks_ == 2);
  REQUIRE(result.progress_.verified_bytes_ == 6);
  REQUIRE(result.progress_.input_bytes_ == data.size());
  REQUIRE(test::check_xz_input(data));
  for (auto member : { &xz::limits::max_output_bytes_,
         &xz::limits::max_input_bytes_,
         &xz::limits::max_metadata_bytes_,
         &xz::limits::max_chunks_,
         &xz::limits::max_streams_ }) {
    auto short_limit = exact;
    --(short_limit.*member);
    REQUIRE(decode(data, short_limit).failure_.has_value());
    short_limit.*member = 0;
    REQUIRE(decode(data, short_limit).failure_.has_value());
  }
  auto short_limit = exact;
  short_limit.max_records_ = 1;
  REQUIRE(diagnostic(decode(data, short_limit)).field_ == field::block_count);
  short_limit.max_records_ = std::numeric_limits<std::size_t>::max();
  REQUIRE(xz::decoder::workspace_size(short_limit) == 0);
  xz::decoder decoder;
  REQUIRE(decoder.reset(short_limit, {}).error_if()->code_ == errc::numeric_overflow);
  data.at(100) ^= std::byte{ 1 };
  auto const invalid = decode(data, exact);
  REQUIRE(diagnostic(invalid) == failure{ errc::checksum_mismatch, field::checksum, 800 });
  REQUIRE(invalid.progress_.frames_ == 1);
  REQUIRE(invalid.progress_.verified_bytes_ == 3);
  REQUIRE(invalid.progress_.delivered_bytes_ == 6);
  data.at(100) ^= std::byte{ 1 };
  data.pop_back();
  REQUIRE(diagnostic(decode(data)).code_ == errc::truncated_input);
}

TEST_CASE("XZ filter pipeline carries split branch words across chunks and resets per block", "[xz]")
{
  constexpr std::array instruction{ std::byte{ 0x48 },
    std::byte{},
    std::byte{},
    std::byte{ 1 },
    std::byte{ 0xff },
    std::byte{ 0xff },
    std::byte{ 0xff },
    std::byte{ 0xeb } };
  buffer data;
  for (unsigned i = 0; i < 80; ++i) { data.insert(data.end(), instruction.begin(), instruction.end()); }
  data.push_back(std::byte{ 5 });
  for (auto branch : { xz::bcj::arm, xz::bcj::powerpc }) {
    for (auto check : { xz::check::none, xz::check::crc32, xz::check::crc64 }) {
      xz::encode_options const options{ .block_size_ = 159,
        .chunk_size_ = 37,
        .max_records_ = 5,
        .properties_ = { .dictionary_size_ = 4096 },
        .check_ = check,
        .filters_ = { .branch_ = branch, .start_offset_ = 0xfffffff4U, .delta_distance_ = 3 } };
      auto const file = pack(data, options);
      auto const result = decode(file);
      REQUIRE(result.data_ == data);
      REQUIRE(result.progress_.complete_);
      REQUIRE(result.progress_.verified_bytes_ == (check == xz::check::none ? 0 : data.size()));
      REQUIRE(result.progress_.blocks_ == 5);
      REQUIRE(test::check_xz_input(file));
      if (check == xz::check::none) {
        auto prefix = file;
        auto const tail = test::xz_fixture();
        prefix.insert(prefix.end(), tail.begin(), tail.end());
        auto const seen = decode(prefix);
        REQUIRE(seen.progress_.complete_);
        REQUIRE(seen.progress_.verified_bytes_ == 0);
      }
    }
  }
  auto const original = test::xz_fixture();
  // Delta before ARM is outside the ordered chain supported here.
  auto const invalid = std::array{ std::byte{ 3 },
    std::byte{ 2 },
    std::byte{ 3 },
    std::byte{ 1 },
    std::byte{},
    std::byte{ 7 },
    std::byte{},
    std::byte{ 33 },
    std::byte{ 1 },
    std::byte{},
    std::byte{},
    std::byte{} };
  auto const prefix = bytes(original).first(12);
  buffer bad(prefix.begin(), prefix.end());
  bad.insert(bad.end(), invalid.begin(), invalid.end());
  bad.resize(28);
  repair(bad, bytes(bad).subspan(12, 12), 24);
  REQUIRE(diagnostic(decode(bad)) == failure{ errc::unsupported_coder, field::method, 136 });
}

TEST_CASE("LZMA2 and XZ writers stop at exact budgets, failed callbacks and cancellation", "[xz][lzma2]")
{
  buffer const plain(256, std::byte{ 'A' });
  auto check = [&](auto options) -> void {
    auto const expected = pack(plain, options);
    options.max_input_bytes_ = plain.size();
    options.max_output_bytes_ = expected.size();
    REQUIRE(pack(plain, options) == expected);
    source read{ .input_ = plain };
    sink write{};
    --options.max_output_bytes_;
    REQUIRE(encode(read, write, options).error_if()->code_ == errc::output_limit_exceeded);
    ++options.max_output_bytes_;
    --options.max_input_bytes_;
    read.input_ = plain;
    REQUIRE(encode(read, write, options).error_if()->code_ == errc::input_limit_exceeded);
    ++options.max_input_bytes_;
    auto fail = [](std::span<std::byte>) -> dacoexec::read_result { return { .failed_ = true }; };
    REQUIRE(encode(fail, write, options).error_if()->code_ == errc::io_error);
    for (std::size_t call = 1; call <= 3; ++call) {
      read.input_ = plain;
      sink short_write{ .output_ = {}, .fail_ = call };
      REQUIRE(encode(read, short_write, options).error_if()->code_ == errc::io_error);
      REQUIRE(short_write.calls_ == call);
    }
    std::stop_source const stop;
    auto token = stop.get_token();
    read.input_ = plain;
    write = {};
    auto cancel = [&](bytes part) -> dacoexec::write_result {
      static_cast<void>(stop.request_stop());
      token = {};
      return write(part);
    };
    auto const result = encode(read, cancel, options, token);
    REQUIRE(result.value_if()->status_ == dacoexec::encode_status::cancelled);
    REQUIRE(result.value_if()->output_bytes_ == write.output_.size());
    REQUIRE(write.calls_ == 1);
  };
  check(raw::encode_options{ .block_size_ = 128 });
  check(xz::encode_options{ .block_size_ = 128 });
  source read{ .input_ = plain };
  sink write{};
  REQUIRE(xz::encode(read, write, { .block_size_ = 128, .max_records_ = 1 }).error_if()->field_ == field::block_count);
  REQUIRE(write.calls_ == 2);
  REQUIRE(xz::encode(read, write, { .filters_ = { .branch_ = xz::bcj::arm, .start_offset_ = 3 } }).error_if()->code_
          == errc::invalid_argument);
  REQUIRE(
    xz::encode(read, write, { .filters_ = { .delta_distance_ = 257 } }).error_if()->code_ == errc::invalid_argument);
  REQUIRE(xz::encode(read, write, { .chunk_size_ = 65537 }).error_if()->field_ == field::limits);
  REQUIRE(raw::encode(read, write, { .properties_ = { .lc_ = 4, .lp_ = 1 } }).error_if()->field_ == field::flags);
}

// NOLINTEND(cppcoreguidelines-avoid-magic-numbers,readability-magic-numbers)
}// namespace
