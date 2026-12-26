#include "cmake/strict/flac_cases.hpp"
#include "support/flac_schedules.hpp"
#include "support/stream_tests.hpp"
#include <algorithm>
#include <array>
#include <catch2/catch_test_macros.hpp>
#include <cstddef>
#include <cstdint>
#include <dacoexec/decoder.hpp>
#include <dacoexec/detail/flac/md5.hpp>
#include <dacoexec/detail/support/flac_crc.hpp>
#include <dacoexec/encoder.hpp>
#include <dacoexec/errc.hpp>
#include <dacoexec/flac.hpp>
#include <dacoexec/pcm.hpp>
#include <dacoexec/result.hpp>
#include <initializer_list>
#include <limits>
#include <span>
#include <stop_token>

namespace {
namespace flac = dacoexec::flac;
namespace pcm = dacoexec::pcm;
namespace test = dacoexec::test;
using dacoexec::errc;
using dacoexec::field;
using dacoexec::step_status;
using test::stream::buffer;
using test::stream::bytes;
using test::stream::source;
using test::stream::sink;

// NOLINTBEGIN(cppcoreguidelines-avoid-magic-numbers,readability-magic-numbers) Annotated wire fields and test limits.
constexpr flac::limits small{ .max_block_size_ = 512 };

auto observe(bytes input, flac::limits policy = small, std::size_t split = 0) -> test::stream::observation
{ return test::stream::observe<flac::decoder>(input, policy, split); }

auto diagnostic(test::stream::observation const &seen) -> dacoexec::failure
{
  if (seen.failure_) { return *seen.failure_; }
  FAIL("Unexpected FLAC success");
}

auto rejected(bytes input, flac::limits policy = small) -> dacoexec::failure
{ return diagnostic(observe(input, policy)); }

auto octets(std::initializer_list<unsigned> list) -> buffer
{
  buffer result;
  for (auto value : list) { result.push_back(static_cast<std::byte>(value)); }
  return result;
}

auto splits(bytes file) -> test::stream::observation
{
  auto const whole = observe(file, small, file.size());
  for (std::size_t split = 0; split < file.size(); ++split) { REQUIRE(observe(file, small, split) == whole); }
  REQUIRE(test::check_flac_input(file));
  return whole;
}

auto frames(bytes payload, pcm::layout format = { .channels_ = 1, .sample_rate_ = 48000, .bits_per_sample_ = 8 })
  -> buffer
{
  auto const header = dacoexec::detail::flac::stream_header({ .block_size_ = 512, .format_ = format });
  buffer file(header.begin(), header.end());
  file.at(8) = std::byte{};
  file.at(9) = std::byte{ 16 };
  file.insert(file.end(), payload.begin(), payload.end());
  return file;
}

TEST_CASE("PCM geometry validates sample widths, extents and products", "[flac]")
{
  auto const max = std::numeric_limits<std::uint64_t>::max();
  REQUIRE(pcm::measure(pcm::layout{ .sample_frames_ = max / 32, .channels_ = 8, .bits_per_sample_ = 32 }).has_value());
  REQUIRE(pcm::measure(pcm::layout{ .sample_frames_ = 1 + (max / 32), .channels_ = 8, .bits_per_sample_ = 32 })
            .error_if()
            ->code_
          == errc::numeric_overflow);
  REQUIRE_FALSE(pcm::measure(pcm::layout{ .channels_ = 9 }).has_value());
  REQUIRE_FALSE(pcm::measure(pcm::layout{ .channels_ = 0 }).has_value());
  REQUIRE_FALSE(pcm::measure(pcm::layout{ .sample_rate_ = 0 }).has_value());
  REQUIRE_FALSE(pcm::measure(pcm::layout{ .bits_per_sample_ = 33 }).has_value());
  REQUIRE_FALSE(pcm::measure(pcm::view{ .format_ = { .sample_frames_ = 1 }, .samples_ = {} }).has_value());
  REQUIRE(
    pcm::measure(pcm::layout{ .sample_frames_ = 11, .channels_ = 7, .bits_per_sample_ = 17 }).value_if()->packed_bytes_
    == 231);
}

TEST_CASE("FLAC checksums agree across every split and empty updates", "[flac]")
{
  using dacoexec::detail::support::extend_flac_crc8;
  using dacoexec::detail::support::extend_flac_crc16;
  auto const digits = octets({ '1', '2', '3', '4', '5', '6', '7', '8', '9' });
  auto const expected =
    octets({ 0x25, 0xf9, 0xe7, 0x94, 0x32, 0x3b, 0x45, 0x38, 0x85, 0xf5, 0x18, 0x1f, 0x1b, 0x62, 0x4d, 0x0b });
  for (std::size_t i = 0; i <= digits.size(); ++i) {
    auto const prefix = bytes(digits).first(i);
    auto const suffix = bytes(digits).subspan(i);
    REQUIRE(extend_flac_crc8(extend_flac_crc8(0, prefix), suffix) == 0xf4);
    REQUIRE(extend_flac_crc16(extend_flac_crc16(0, prefix), suffix) == 0xfee8);
    dacoexec::detail::flac::md5 checksum;
    checksum.update(prefix);
    checksum.update(suffix);
    REQUIRE(std::ranges::equal(checksum.finish(), expected));
  }
  REQUIRE(extend_flac_crc8(0, {}) == 0);
  REQUIRE(extend_flac_crc16(0, {}) == 0);
}

TEST_CASE("FLAC STREAMINFO checks and frame CRCs have separate publication boundaries", "[flac]")
{
  REQUIRE(test::flac_checks() == 0);
  auto const file = test::flac_fixture();
  auto const parsed = flac::inspect(file);
  REQUIRE(parsed.has_value());
  REQUIRE(parsed.value_if()->format_ == pcm::layout{ .sample_frames_ = 16 });
  REQUIRE(parsed.value_if()->min_frame_bytes_ == 15);
  auto const good = splits(file);
  REQUIRE(good.progress_.complete_);
  REQUIRE(good.data_ == buffer(64));
  REQUIRE(good.progress_.bit_offset_ == file.size() * 8);
  for (std::size_t length = 0; length < file.size(); ++length) {
    auto const prefix = bytes(file).first(length);
    auto const failure = rejected(prefix);
    REQUIRE(failure.code_ == errc::truncated_input);
    REQUIRE(failure.bit_offset_ == length * 8);
    REQUIRE(flac::inspect(prefix).has_value() == (length >= 42));
  }
  auto bad = file;
  bad.at(48) ^= std::byte{ 1 };
  auto const header = splits(bad);
  REQUIRE(diagnostic(header) == dacoexec::failure{ errc::checksum_mismatch, field::header_checksum, 48 * 8 });
  REQUIRE(header.data_.empty());
  bad = file;
  bad.back() ^= std::byte{ 1 };
  auto const crc = splits(bad);
  REQUIRE(diagnostic(crc) == dacoexec::failure{ errc::checksum_mismatch, field::checksum, 55 * 8 });
  REQUIRE(crc.data_.empty());
  REQUIRE(crc.progress_.verified_bytes_ == 0);
  bad = file;
  bad.at(26) ^= std::byte{ 1 };
  auto const checksum = splits(bad);
  REQUIRE(diagnostic(checksum) == dacoexec::failure{ errc::checksum_mismatch, field::checksum, 26 * 8 });
  REQUIRE(checksum.progress_.verified_bytes_ == 64);
  REQUIRE(checksum.data_ == good.data_);
  bad = file;
  bad.at(25) = std::byte{ 15 };
  REQUIRE(rejected(bad).field_ == field::block_count);
  bad.at(25) = std::byte{ 17 };
  REQUIRE(rejected(bad).field_ == field::plain_size);
  bad = file;
  bad.at(0) = std::byte{};
  REQUIRE(diagnostic(splits(bad)) == dacoexec::failure{ errc::invalid_archive, field::signature, 0 });
  bad = file;
  bad.at(7) = std::byte{};
  REQUIRE(rejected(bad).field_ == field::payload_size);
  bad = file;
  bad.at(8) = std::byte{};
  REQUIRE(rejected(bad).field_ == field::block_count);
  bad = file;
  bad.at(18) = bad.at(19) = std::byte{};
  REQUIRE(rejected(bad).code_ == errc::unsupported_coder);
}

TEST_CASE("FLAC variable numbering, partition escapes, LPC and wasted low bits resume across every split", "[flac]")
{
  // Mono 8-bit, variable blocking at 48 kHz. Frame 0 is fixed predictor 0,
  // two escape partitions of widths 0 and 3. Samples 16..31 use LPC order 1,
  // coefficient 1, shift 0 and Rice2 parameter 0 with all-zero residuals.
  // Sample 32 starts a short constant frame with three wasted low bits.
  auto const file = frames(octets({ 0xff,
    0xf9,
    0x6a,
    0,
    0,
    15,
    0x39,
    0x10,
    0x07,
    0xc1,
    0xe3,
    0x97,
    0x70,
    0x53,
    0xba,
    0xb9,
    0xff,
    0xf9,
    0x6a,
    0,
    16,
    15,
    0x6e,
    0x40,
    0xf7,
    0x10,
    0x28,
    0x03,
    0xff,
    0xf8,
    0x8c,
    0xc7,
    0xff,
    0xf9,
    0x6a,
    0,
    32,
    3,
    0xb3,
    0x01,
    0x3b,
    0x60,
    0xdd }));
  auto const seen = splits(file);
  REQUIRE(seen.progress_.complete_);
  REQUIRE(seen.progress_.frames_ == 3);
  buffer expected(8);
  for (int i = -4; i < 4; ++i) { expected.push_back(static_cast<std::byte>(i)); }
  expected.insert(expected.end(), 16, std::byte{ 0xf7 });
  expected.insert(expected.end(), 4, std::byte{ 0xd8 });
  REQUIRE(seen.data_ == expected);
  for (std::size_t end = 43; end < file.size(); ++end) {
    if (end == 58 || end == 74) { continue; }// Unspecified total and MD5 admit complete frame prefixes.
    auto const failure = rejected(bytes(file).first(end));
    REQUIRE(failure.code_ == errc::truncated_input);
    REQUIRE(failure.bit_offset_ == end * 8);
  }
  auto reordered = file;
  std::swap_ranges(reordered.begin() + 42, reordered.begin() + 58, reordered.begin() + 58);
  REQUIRE(diagnostic(splits(reordered)) == dacoexec::failure{ errc::invalid_frame, field::integer, 46 * 8 });
}

TEST_CASE("FLAC checks predictors, wasted bits and residual partitions before reconstructing", "[flac]")
{
  auto const malformed = [](std::initializer_list<unsigned> body) -> dacoexec::failure {
    auto frame = octets({ 0xff, 0xf9, 0x6a, 0, 0, 15, 0x39 });
    for (auto item : body) { frame.push_back(static_cast<std::byte>(item)); }
    return diagnostic(splits(frames(frame)));
  };
  REQUIRE(malformed({ 0x12, 0, 0x10, 0x4d, 0x61 }).field_ == field::block_count);// 16 partitions, one warmup
  REQUIRE(malformed({ 0x40, 1, 0x18, 0, 0x38, 0xa2 }).field_ == field::flags);// negative shift
  REQUIRE(malformed({ 0x40, 1, 0xf0, 0xcd, 0x4a }).field_ == field::code_length);// reserved precision
  REQUIRE(malformed({ 0x12, 0x7f, 0, 8, 0x86, 0x91 }).field_ == field::integer);// +127 plus 1
  REQUIRE(
    malformed({ 0x10, 0x43, 0xc3, 0xff, 0xff, 0xff, 0xf8, 0x4c, 0xde }).field_ == field::integer);// >31 magnitude bits
  // The wasted-bit unary field starts at bit 400, just after the subframe header.
  auto const wasted = dacoexec::failure{ errc::invalid_payload, field::code_length, 400 };
  REQUIRE(malformed({ 1, 1, 0x95, 0xc9 }) == wasted);
  auto const wide = frames(octets({ 0xff, 0xf9, 0x6a, 0, 0, 15, 0x39, 1, 0, 1 }),
    { .channels_ = 1, .sample_rate_ = 48000, .bits_per_sample_ = 16 });
  REQUIRE(diagnostic(splits(wide)) == wasted);
  REQUIRE(diagnostic(splits(bytes(wide).first(51))) == dacoexec::failure{ errc::truncated_input, field::input, 408 });
}

TEST_CASE("FLAC restores left-side, side-right and full-width odd mid-side differences", "[flac]")
{
  pcm::layout format{ .sample_rate_ = 48000, .bits_per_sample_ = 8 };
  buffer samples;
  for (unsigned i = 0; i < 16; ++i) {
    samples.push_back(std::byte{ 127 });
    samples.push_back(std::byte{ 128 });
  }
  REQUIRE(
    splits(frames(octets({ 0xff, 0xf9, 0x6a, 0x80, 0, 15, 0x32, 0, 0x7f, 0, 0x7f, 0x80, 0x5c, 0x61 }), format)).data_
    == samples);
  REQUIRE(
    splits(frames(octets({ 0xff, 0xf9, 0x6a, 0x90, 0, 15, 0x90, 0, 0x7f, 0x80, 0x40, 0, 0x41, 0xcb }), format)).data_
    == samples);
  REQUIRE(
    rejected(frames(octets({ 0xff, 0xf9, 0x6a, 0x80, 0, 15, 0x32, 0, 0x7f, 0, 0x80, 0x80, 0xde, 0x6e }), format)).field_
    == field::integer);
  format.bits_per_sample_ = 32;
  for (bool const reverse : { false, true }) {
    auto frame = octets({ 0xff, 0xf9, 0x6a, 0xa0, 0, 15, 0x71, 0, 255, 255, 255, 255, 0 });
    auto const side =
      reverse ? octets({ 0x80, 0, 0, 0, 0x80, 0x22, 0xcc }) : octets({ 0x7f, 255, 255, 255, 0x80, 0x88, 0xcf });
    frame.insert(frame.end(), side.begin(), side.end());
    auto const pair =
      reverse ? octets({ 0, 0, 0, 128, 255, 255, 255, 127 }) : octets({ 255, 255, 255, 127, 0, 0, 0, 128 });
    buffer expected;
    for (unsigned i = 0; i < 16; ++i) { expected.insert(expected.end(), pair.begin(), pair.end()); }
    auto const seen = splits(frames(frame, format));
    REQUIRE(seen.progress_.complete_);
    REQUIRE(seen.data_ == expected);
  }
}

TEST_CASE("FLAC bounds metadata, sample frames and packed output before writing scratch", "[flac]")
{
  auto const file = test::flac_fixture();
  flac::limits const limits{ .max_output_bytes_ = 64,
    .max_input_bytes_ = file.size(),
    .max_metadata_bytes_ = 38,
    .max_frames_ = 1,
    .max_samples_ = 32,
    .max_block_size_ = 16,
    .max_channels_ = 2,
    .max_sample_rate_ = 44100 };
  REQUIRE(observe(file, limits).progress_.complete_);
  auto policy = limits;
  --policy.max_input_bytes_;
  REQUIRE(rejected(file, policy).code_ == errc::input_limit_exceeded);
  policy = limits;
  --policy.max_metadata_bytes_;
  REQUIRE(rejected(file, policy).field_ == field::extra);
  policy = limits;
  --policy.max_frames_;
  REQUIRE(rejected(file, policy).field_ == field::frame_count);
  policy = limits;
  --policy.max_samples_;
  REQUIRE(rejected(file, policy).field_ == field::plain_size);
  policy = limits;
  --policy.max_sample_rate_;
  REQUIRE(rejected(file, policy).field_ == field::method);
  policy = limits;
  --policy.max_channels_;
  REQUIRE(rejected(file, policy).field_ == field::flags);
  policy = limits;
  --policy.max_output_bytes_;
  REQUIRE(rejected(file, policy).code_ == errc::output_limit_exceeded);
  policy = limits;
  --policy.max_block_size_;
  std::array<std::byte, 256> scratch{};
  flac::decoder stream;
  REQUIRE(stream.reset(policy, scratch).has_value());
  auto const bad = stream.step(file, true, {}, 65536);
  REQUIRE(bad.error_if()->field_ == field::block_count);
  REQUIRE(stream.progress().reserved_bytes_ == 0);
  REQUIRE(scratch == std::array<std::byte, 256>{});
  REQUIRE(stream.reset(limits, scratch).has_value());
  REQUIRE(*stream.step(file, true, {}, 65536).value_if() == step_status::need_output);
  REQUIRE(stream.progress().decoded_bytes_ == 64);
  REQUIRE(stream.progress().verified_bytes_ == 64);
  REQUIRE(stream.progress().delivered_bytes_ == 0);
  REQUIRE_FALSE(stream.md5_verified());
  REQUIRE(*stream.cancel().value_if() == step_status::cancelled);
  REQUIRE(stream.reset(limits, scratch).has_value());
  REQUIRE(stream.step({}, false, {}, 0).error_if()->field_ == field::work);
  REQUIRE_FALSE(stream.reset({ .max_block_size_ = 0 }, scratch).has_value());
  REQUIRE_FALSE(stream.reset({ .max_channels_ = 0 }, scratch).has_value());
  REQUIRE_FALSE(stream.reset({ .max_block_size_ = 65536 }, scratch).has_value());
  REQUIRE_FALSE(stream.reset({ .max_channels_ = 9 }, scratch).has_value());
  auto unknown = file;
  unknown.at(25) = std::byte{};
  policy = limits;
  --policy.max_output_bytes_;
  REQUIRE(rejected(unknown, policy).code_ == errc::output_limit_exceeded);
  policy = limits;
  --policy.max_samples_;
  REQUIRE(rejected(unknown, policy).field_ == field::block_count);
}

TEST_CASE("FLAC skips bounded metadata and validates type, padding and duplicate singleton blocks", "[flac]")
{
  auto const file = test::flac_fixture();
  auto const metadata = [&](buffer const &extra) -> buffer {
    auto const prefix = bytes(file).first(42);
    auto const rest = bytes(file).subspan(42);
    buffer wire(prefix.begin(), prefix.end());
    wire.at(4) = std::byte{};
    wire.insert(wire.end(), extra.begin(), extra.end());
    wire.insert(wire.end(), rest.begin(), rest.end());
    return wire;
  };
  auto const small_file = metadata(octets({ 1, 0, 0, 0, 0x82, 0, 0, 4, 'T', 'E', 'S', 'T' }));
  REQUIRE(splits(small_file).data_ == buffer(64));
  REQUIRE(rejected(metadata(octets({ 128, 0, 0, 0 }))).field_ == field::block_type);
  REQUIRE(rejected(metadata(octets({ 255, 0, 0, 0 }))).field_ == field::block_type);
  REQUIRE(rejected(metadata(octets({ 3, 0, 0, 0, 131, 0, 0, 0 }))).field_ == field::block_type);
  REQUIRE(rejected(metadata(octets({ 131, 0, 0, 17 }))).field_ == field::payload_size);
  REQUIRE(rejected(metadata(octets({ 130, 0, 0, 3 }))).field_ == field::payload_size);
  REQUIRE(rejected(metadata(octets({ 133, 0, 1, 139 }))).field_ == field::payload_size);
  REQUIRE(rejected(metadata(octets({ 134, 0, 0, 31 }))).field_ == field::payload_size);
  REQUIRE(diagnostic(splits(metadata(octets({ 129, 0, 0, 3, 0, 0, 1 }))))
          == dacoexec::failure{ errc::invalid_archive, field::padding, 48 * 8 });
  auto blocks = octets({ 129, 0, 64, 0 });
  blocks.resize(4 + 16384);
  auto const padded = metadata(blocks);
  auto const extent = 38 + blocks.size();
  REQUIRE(observe(padded, { .max_metadata_bytes_ = extent }).progress_.complete_);
  REQUIRE(rejected(padded, { .max_metadata_bytes_ = extent - 1 }).field_ == field::extra);
}

TEST_CASE("FLAC typed views pack planar samples for all native widths and counts", "[flac]")
{
  for (unsigned depth = 4; depth <= 32; ++depth) {
    for (unsigned channels = 1; channels <= 8; ++channels) {
      auto const width = (depth + 7) / 8;
      auto const half = std::uint64_t{ 1 } << (depth - 1);
      auto const low = -static_cast<std::int64_t>(half);
      constexpr std::size_t count = 33;
      std::array<std::int32_t, count * 8> samples{};
      buffer expected;
      for (unsigned i = 0; i < count; ++i) {
        for (unsigned ch = 0; ch < channels; ++ch) {
          std::int64_t value = static_cast<int>(ch) - 3;
          if (i == 0) { value = low; }
          if (i == 1) { value = -low - 1; }
          samples.at((ch * count) + i) = static_cast<std::int32_t>(value);
          for (unsigned j = 0; j < width; ++j) {
            expected.push_back(static_cast<std::byte>(static_cast<std::uint64_t>(value) >> (j * 8U)));
          }
        }
      }
      pcm::view input{ .format_ = { .sample_frames_ = count,
                         .channels_ = channels,
                         .sample_rate_ = 12345,
                         .bits_per_sample_ = depth,
                         .order_ = pcm::interleaving::planar },
        .samples_ = std::span(samples).first(count * channels) };
      sink out{};
      auto const encoded = flac::encode(input, out, { .block_size_ = 16 });
      REQUIRE(encoded.has_value());
      REQUIRE(encoded.value_if()->frames_ == 3);
      REQUIRE(encoded.value_if()->blocks_ == 3);
      REQUIRE(encoded.value_if()->input_bytes_ == expected.size());
      REQUIRE(encoded.value_if()->output_bytes_ == out.output_.size());
      auto const metadata = flac::inspect(out.output_);
      REQUIRE(metadata.has_value());
      input.format_.order_ = pcm::interleaving::interleaved;
      REQUIRE(metadata.value_if()->format_ == input.format_);
      REQUIRE(metadata.value_if()->md5_ != flac::digest{});
      auto const seen = observe(out.output_);
      REQUIRE(seen.progress_.complete_);
      REQUIRE(seen.data_ == expected);
      REQUIRE(test::check_flac_input(out.output_));
    }
  }
}

TEST_CASE("FLAC streaming writes honor known totals, MD5, fixed predictions and final fragments", "[flac]")
{
  auto const reference = test::flac_fixture();
  auto const info = flac::inspect(reference);
  buffer zeroes(64);
  flac::encode_options options{
    .block_size_ = 16, .max_input_bytes_ = 64, .format_ = info.value_if()->format_, .md5_ = info.value_if()->md5_
  };
  source read{ .input_ = zeroes };
  sink write{};
  auto const encoded = flac::encode(read, write, options);
  REQUIRE(encoded.has_value());
  REQUIRE(write.output_.at(50) == std::byte{});
  REQUIRE(splits(write.output_).data_ == zeroes);
  options.max_output_bytes_ = write.output_.size();
  read = { .input_ = zeroes, .page_ = 64, .separate_ = true };
  sink same{};
  REQUIRE(flac::encode(read, same, options).has_value());
  REQUIRE(same.output_ == write.output_);
  --options.max_output_bytes_;
  read = { .input_ = zeroes };
  REQUIRE(flac::encode(read, same, options).error_if()->code_ == errc::output_limit_exceeded);
  ++options.max_output_bytes_;
  --options.max_input_bytes_;
  read = { .input_ = zeroes };
  REQUIRE(flac::encode(read, same, options).error_if()->code_ == errc::input_limit_exceeded);
  ++options.max_input_bytes_;
  options.md5_.front() ^= std::byte{ 1 };
  REQUIRE(flac::encode(read, same, options).error_if()->code_ == errc::checksum_mismatch);
  read = { .input_ = bytes(zeroes).first(60) };
  REQUIRE(flac::encode(read, same, options).error_if()->field_ == field::plain_size);
  read = { .input_ = bytes(zeroes).first(63) };
  REQUIRE(flac::encode(read, same).error_if()->field_ == field::plain_size);
  read = { .input_ = {} };
  sink empty{};
  auto const no_samples = flac::encode(read, empty);
  REQUIRE(no_samples.value_if()->frames_ == 0);
  REQUIRE(empty.output_.size() == 42);
  REQUIRE(splits(empty.output_).progress_.complete_);
  buffer ramp(512);
  for (std::size_t i = 0; i < ramp.size(); ++i) { ramp.at(i) = static_cast<std::byte>(i % 128); }
  read = { .input_ = ramp };
  sink fixed{};
  REQUIRE(flac::encode(read, fixed, { .block_size_ = 128, .format_ = { .channels_ = 1, .bits_per_sample_ = 8 } })
      .has_value());
  REQUIRE(fixed.output_.at(50) == std::byte{ 20 });// fixed order two
  REQUIRE(splits(fixed.output_).data_ == ramp);
  auto const noise = octets({ 0, 128, 255, 127 });
  read = { .input_ = noise };
  sink verbatim{};
  REQUIRE(flac::encode(read, verbatim, { .format_ = { .channels_ = 1 } }).has_value());
  REQUIRE(verbatim.output_.at(50) == std::byte{ 2 });
  REQUIRE(splits(verbatim.output_).data_ == noise);
}

TEST_CASE("FLAC writer checks input samples, failed calls, cancellation and callback rebinding", "[flac]")
{
  sink out{};
  source read{ .input_ = {} };
  REQUIRE_FALSE(flac::encode(read, out, { .block_size_ = 15 }).has_value());
  REQUIRE_FALSE(flac::encode(read, out, { .block_size_ = 65536 }).has_value());
  REQUIRE_FALSE(flac::encode(read, out, { .format_ = { .sample_frames_ = flac::maximum_samples + 1 } }).has_value());
  REQUIRE_FALSE(flac::encode(read, out, { .format_ = { .sample_rate_ = flac::maximum_rate + 1 } }).has_value());
  REQUIRE_FALSE(flac::encode(read, out, { .format_ = { .bits_per_sample_ = 3 } }).has_value());
  REQUIRE_FALSE(flac::encode(read, out, { .format_ = { .order_ = pcm::interleaving::planar } }).has_value());
  REQUIRE(out.output_.empty());
  std::array<std::int32_t, 64> data{};
  data.front() = 128;
  pcm::view view{ .format_ = { .sample_frames_ = 32, .bits_per_sample_ = 8 }, .samples_ = data };
  REQUIRE(flac::encode(view, out).error_if()->field_ == field::integer);
  REQUIRE(out.output_.empty());
  auto const invalid = octets({ 8 });
  read = { .input_ = invalid };
  REQUIRE(flac::encode(read, out, { .format_ = { .channels_ = 1, .bits_per_sample_ = 4 } }).error_if()->field_
          == field::integer);
  auto const failing = [](std::span<std::byte>) -> dacoexec::read_result { return { .failed_ = true }; };
  REQUIRE(flac::encode(failing, out).error_if()->code_ == errc::io_error);
  data.front() = -128;
  for (unsigned const call : { 1U, 2U, 3U }) {
    sink failed{ .output_ = {}, .fail_ = call };
    REQUIRE(flac::encode(view, failed, { .block_size_ = 16 }).error_if()->code_ == errc::io_error);
  }
  std::stop_source stop;
  auto token = stop.get_token();
  sink accepted{};
  auto const cancel = [&](bytes part) -> dacoexec::write_result {
    auto const result = accepted(part);
    if (accepted.calls_ == 2) {
      stop.request_stop();
      token = {};
    }
    return result;
  };
  auto const cancelled = flac::encode(view, cancel, { .block_size_ = 16 }, token);
  REQUIRE(cancelled.has_value());
  REQUIRE(cancelled.value_if()->status_ == dacoexec::encode_status::cancelled);
  REQUIRE(cancelled.value_if()->frames_ == 1);
  REQUIRE(cancelled.value_if()->input_bytes_ == 32);
  REQUIRE(cancelled.value_if()->output_bytes_ == accepted.output_.size());
  auto const stopped = flac::encode(view, accepted, {}, stop.get_token());
  REQUIRE(stopped.value_if()->output_bytes_ == 0);
  sink rebound{};
  auto const replace = [&](bytes part) -> dacoexec::write_result {
    view = {};
    return rebound(part);
  };
  REQUIRE(flac::encode(view, replace, { .block_size_ = 16 }).has_value());
  buffer expected(data.size());
  expected.front() = std::byte{ 128 };
  REQUIRE(splits(rebound.output_).data_ == expected);
}

// NOLINTEND(cppcoreguidelines-avoid-magic-numbers,readability-magic-numbers)
}// namespace
