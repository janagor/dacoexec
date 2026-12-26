#include "cmake/strict/brotli_cases.hpp"
#include "support/archive_schedules.hpp"
#include "support/brotli_schedules.hpp"
#include "support/stream_tests.hpp"
#include <algorithm>
#include <array>
#include <catch2/catch_test_macros.hpp>
#include <cstddef>
#include <dacoexec/brotli.hpp>
#include <dacoexec/decoder.hpp>
#include <dacoexec/detail/brotli/dictionary.hpp>
#include <dacoexec/detail/brotli/encode.hpp>
#include <dacoexec/detail/codec/low_bits.hpp>
#include <dacoexec/detail/codec/step.hpp>
#include <dacoexec/encoder.hpp>
#include <dacoexec/errc.hpp>
#include <dacoexec/result.hpp>
#include <initializer_list>
#include <limits>
#include <span>
#include <stop_token>

namespace {
namespace brotli = dacoexec::brotli;
namespace wire = dacoexec::detail::brotli;
namespace test = dacoexec::test;
using dacoexec::errc;
using dacoexec::field;
using dacoexec::step_status;
using test::stream::buffer;
using test::stream::bytes;
using test::stream::source;
using test::stream::sink;

// NOLINTBEGIN(cppcoreguidelines-avoid-magic-numbers,readability-magic-numbers) Annotated wire fields and test limits.
constexpr brotli::limits small{ .max_window_bits_ = 16, .max_trees_ = 2 };

auto observe(bytes input, brotli::limits policy = small, std::size_t split = 0) -> test::stream::observation
{ return test::stream::observe<brotli::decoder>(input, policy, split); }

auto diagnostic(test::stream::observation const &seen) -> dacoexec::failure
{
  if (seen.failure_) { return *seen.failure_; }
  FAIL("Unexpected Brotli success");
}

auto rejected(bytes input, brotli::limits policy = small) -> dacoexec::failure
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
  REQUIRE(test::check_brotli_input(file));
  return whole;
}

TEST_CASE("Brotli reads bounded low fields without pulling past a split", "[brotli]")
{
  namespace codec = dacoexec::detail::codec;
  auto const file = octets({ 0xf0, 0xbe, 0xca, 0xef, 0xff });
  codec::session state{};
  codec::step_io pages{ .state_ = state, .input_ = bytes(file).first(2), .output_ = {} };
  state.final_bytes_ = file.size();
  codec::low_bits<24> bits;
  REQUIRE(*bits.read(pages, 0, field::input).value_if() == 0);
  REQUIRE(*bits.read(pages, 7, field::input).value_if() == 0x70);
  auto const partial = bits.read(pages, 24, field::input);
  REQUIRE_FALSE(partial.value_if()->has_value());
  REQUIRE(state.progress_.bit_offset_ == 7);
  pages.input_ = bytes(file).subspan(2);
  REQUIRE(*bits.read(pages, 24, field::input).value_if() == 0xdf957d);
  REQUIRE(state.progress_.bit_offset_ == 31);
  REQUIRE(pages.input_.size() == 1);
  REQUIRE(bits.alignment() == 1);
  REQUIRE(bits.read(pages, 25, field::input).error_if()->code_ == errc::invalid_argument);
  REQUIRE(bits.align(pages).has_value());
  REQUIRE(state.progress_.bit_offset_ == 32);
}

TEST_CASE("Brotli final markers and uncompressed blocks enforce canonical lengths and padding", "[brotli]")
{
  REQUIRE(test::brotli_checks() == 0);
  // WBITS 16, ISLAST and ISLASTEMPTY, five zero bits.
  auto const empty = splits(octets({ 6 }));
  REQUIRE(empty.progress_.complete_);
  REQUIRE(empty.progress_.blocks_ == 1);
  REQUIRE(empty.progress_.verified_bytes_ == 0);
  auto const padded = splits(octets({ 0x86 }));
  REQUIRE(diagnostic(padded) == dacoexec::failure{ errc::invalid_payload, field::padding, 3 });
  REQUIRE(padded.progress_.blocks_ == 0);
  REQUIRE(rejected(octets({ 6, 0 })).field_ == field::end_of_stream);
  REQUIRE(rejected(octets({ 0x11 })).code_ == errc::unsupported_coder);
  REQUIRE(rejected(octets({ 0x3b })).code_ == errc::capacity_exceeded);
  REQUIRE(rejected(octets({ 4, 0, 0 })).field_ == field::plain_size);
  REQUIRE(rejected(octets({ 0, 0, 0x30 })).field_ == field::padding);
  auto const stored = octets({ 0x20, 0, 0x10, 'a', 'b', 'c', 3 });
  auto const seen = splits(stored);
  REQUIRE(seen.progress_.complete_);
  REQUIRE(seen.data_ == octets({ 'a', 'b', 'c' }));
  REQUIRE(seen.progress_.blocks_ == 2);
  REQUIRE(seen.progress_.input_bytes_ == stored.size());
  REQUIRE(seen.progress_.bit_offset_ == 8 * stored.size());
  auto const file = bytes(stored);
  for (std::size_t i = 0; i < file.size(); ++i) {
    auto const error = diagnostic(splits(bytes(file).first(i)));
    REQUIRE(error.code_ == errc::truncated_input);
    REQUIRE(error.bit_offset_ == i * 8);
  }
}

TEST_CASE("Brotli skips metadata in bounded slices and accounts for every block", "[brotli]")
{
  // Final metadata, one length byte and a three-byte payload.
  auto const meta = octets({ 0x5a, 2, 'a', 'b', 'c' });
  auto policy = small;
  policy.max_metadata_bytes_ = 3;
  policy.max_output_bytes_ = 0;
  policy.max_input_bytes_ = meta.size();
  policy.max_blocks_ = 1;
  REQUIRE(observe(meta, policy).progress_.complete_);
  --policy.max_metadata_bytes_;
  REQUIRE(rejected(meta, policy).field_ == field::extra);
  REQUIRE(rejected(octets({ 0x3a })).field_ == field::reserved);
  REQUIRE(rejected(octets({ 0x9a, 2, 0 })).field_ == field::extra);
  // Two non-final metadata blocks, each zero-filled through alignment.
  auto const twice = octets({ 0x2c, 1, 'a', 'b', 'c', 0x56, 0, 'd', 'e', 3 });
  REQUIRE(splits(twice).progress_.blocks_ == 3);
  REQUIRE(rejected(twice, { .max_metadata_bytes_ = 4 }).code_ == errc::capacity_exceeded);
  auto large = octets({ 0x9a, 0xff, 0xff });
  large.resize(large.size() + 65536);
  auto const seen = observe(large);
  REQUIRE(seen.progress_.complete_);
  REQUIRE(seen.progress_.input_bytes_ == large.size());
  REQUIRE(seen.data_.empty());
}

TEST_CASE("Brotli command widths and distance ranges share exact inverse boundaries", "[brotli]")
{
  for (unsigned code = 128; code < 704; ++code) {
    auto const pair = wire::split(code);
    REQUIRE(wire::combine(pair.insert_, pair.copy_) == code);
  }
  for (unsigned postfix = 0; postfix < 4; ++postfix) {
    wire::distance_parameters const params{ .postfix_ = postfix, .direct_ = 15U << postfix };
    REQUIRE(params.distance({ .symbol_ = 16, .extra_ = 0 }) == 1);
    REQUIRE(params.distance({ .symbol_ = 16 + params.direct_, .extra_ = 0 }) == params.direct_ + 1);
    REQUIRE(params.bits(params.alphabet() - 1) == 24);
    REQUIRE(params.distance({ .symbol_ = params.alphabet() - 1, .extra_ = 0xffffff })
            == params.direct_ + (((1U << 26U) - 4U) * (1U << postfix)));
  }
  wire::recent cache;
  cache.remember(1);
  REQUIRE(cache.lookup(4) == 0);
  REQUIRE(cache.lookup(5) == 2);
  REQUIRE(cache.lookup(10) == 3);
}

TEST_CASE("Brotli checks dictionary references independently of the sliding window", "[brotli]")
{
  // WBITS 16, MLEN 4, singleton command 130, distance code 16 with extra 0.
  auto const file = octets({ 0x62, 0, 0, 0, 4, 0x40, 8, 0x12, 0x10 });
  auto const seen = splits(file);
  REQUIRE(seen.progress_.complete_);
  REQUIRE(seen.data_ == octets({ 't', 'i', 'm', 'e' }));
  auto beyond = file;
  beyond.back() = std::byte{ 63 };
  beyond.resize(12);
  REQUIRE(diagnostic(splits(beyond)).field_ == field::dictionary);
  // Copy 2 at distance 4 before the first byte cannot be a dictionary word.
  auto const short_word = octets({ 0x22, 0, 0, 0, 0x44, 0x58, 0, 0x12, 0 });
  REQUIRE(diagnostic(splits(short_word)).field_ == field::dictionary);
  // Insert 'a', copy two at distance 1, then request the last distance minus one.
  auto const zero = octets({ 0x82, 0, 0, 0, 0x44, 0x58, 0x21, 2, 0x48, 0x41, 0xc4, 0 });
  auto const bad = splits(zero);
  REQUIRE(diagnostic(bad).field_ == field::match_distance);
  REQUIRE(bad.data_ == octets({ 'a', 'a', 'a' }));
  wire::word word;
  REQUIRE_FALSE(word.expand({ .length_ = 3, .index_ = 0 }));
  REQUIRE_FALSE(word.expand({ .length_ = 25, .index_ = 0 }));
  for (unsigned length = 4; length <= 24; ++length) {
    auto const bits = wire::word_bits.at(length);
    REQUIRE_FALSE(word.expand({ .length_ = length, .index_ = 121U << bits }));
    for (unsigned transform = 0; transform < 121; ++transform) {
      REQUIRE(word.expand({ .length_ = length, .index_ = ((transform + 1) << bits) - 1 }));
      REQUIRE(word.view().size() <= 37);
    }
  }
}

TEST_CASE("Brotli switches literal blocks and bounds context map runs", "[brotli]")
{
  // Two literal types of length one. RLEMAX 6, run of 64 zeros,
  // then 64 index ones. The second type selects the 'B' tree.
  auto const file = octets({ 0x22,
    0,
    0x20,
    0xa2,
    0,
    0,
    0x40,
    0xac,
    0xf2,
    1,
    0xff,
    0xff,
    0xff,
    0xff,
    0xff,
    0xff,
    0xff,
    0xff,
    0x44,
    0x50,
    8,
    5,
    4,
    1,
    0 });
  auto const seen = splits(file);
  REQUIRE(seen.progress_.complete_);
  REQUIRE(seen.data_ == octets({ 'A', 'B' }));
  REQUIRE(rejected(file, { .max_trees_ = 1 }).field_ == field::table_count);
  // A second zero run of 65 overruns the context map. With 64 the
  // second declared index is absent, violating RFC 7932 section 7.3.
  auto bad = octets({ 0x22, 0, 0x20, 0xa2, 0, 0, 0x40, 0xac, 0xf2, 1, 2, 0x22, 0x28, 0x84, 2, 0x82, 0, 0 });
  REQUIRE(diagnostic(splits(bad)).field_ == field::selector);
  bad.at(10) = std::byte{};
  REQUIRE(diagnostic(splits(bad)).field_ == field::selector);
}

TEST_CASE("Brotli expands maximal context maps in bounded work slices", "[brotli]")
{
  // 256 literal block types, two declared trees and 16,384 zero indexes.
  // The first stream uses a singleton. The second uses RLE code 14.
  for (auto const &suffix : { octets({ 0x21, 0 }), octets({ 0xb1, 0xc3, 1, 0 }) }) {
    auto file = octets({ 2, 0, 0xe0, 0xff, 0x11, 0x20 });
    file.resize(72);
    file.insert(file.end(), suffix.begin(), suffix.end());
    brotli::decoder decoder;
    auto const scratch = test::replay_storage(decoder.workspace_size(small));
    REQUIRE(decoder.reset(small, scratch).has_value());
    auto const result = decoder.step(file, true, {}, 2048);
    REQUIRE(result.error_if() != nullptr);
    REQUIRE(result.error_if()->field_ == field::selector);
    REQUIRE(test::check_brotli_input(file));
  }
}

TEST_CASE("Brotli exact budgets survive truncation, cancellation and reset", "[brotli]")
{
  auto const file = test::brotli_fixture();
  brotli::limits policy{ .max_output_bytes_ = 1000,
    .max_input_bytes_ = file.size(),
    .max_blocks_ = 1,
    .max_window_bits_ = 10,
    .max_trees_ = 1 };
  auto const seen = splits(file);
  REQUIRE(seen.progress_.complete_);
  REQUIRE(observe(file, policy) == seen);
  for (std::size_t end = 0; end < file.size(); ++end) {
    auto const short_file = bytes(file).first(end);
    auto const error = diagnostic(splits(short_file));
    REQUIRE(error.code_ == errc::truncated_input);
    REQUIRE(error.bit_offset_ == end * 8);
    auto cap = policy;
    cap.max_input_bytes_ = end;
    REQUIRE(rejected(file, cap).code_ == errc::input_limit_exceeded);
  }
  policy.max_blocks_ = 0;
  REQUIRE(rejected(file, policy).field_ == field::block_count);
  policy.max_blocks_ = 1;
  for (auto cap : { 0U, 999U }) {
    policy.max_output_bytes_ = cap;
    REQUIRE(rejected(file, policy).code_ == errc::output_limit_exceeded);
  }
  for (auto bits : { 0U, 9U, 25U, std::numeric_limits<unsigned>::max() }) {
    REQUIRE(brotli::decoder::workspace_size({ .max_window_bits_ = bits }) == 0);
  }
  for (auto count : { 0U, 257U, std::numeric_limits<unsigned>::max() }) {
    REQUIRE(brotli::decoder::workspace_size({ .max_trees_ = count }) == 0);
  }
  brotli::decoder decoder;
  auto const scratch = test::replay_storage(decoder.workspace_size(small));
  REQUIRE(decoder.reset(small, scratch).has_value());
  REQUIRE(*decoder.step(file, true, {}, 4096).value_if() == step_status::need_output);
  REQUIRE(decoder.progress().reserved_bytes_ == 1000);
  REQUIRE(decoder.progress().decoded_bytes_ == 0);
  REQUIRE(*decoder.cancel().value_if() == step_status::cancelled);
  REQUIRE(decoder.step({}, true, {}, 1).error_if()->field_ == field::session);
  REQUIRE(decoder.reset(small, scratch).has_value());
  REQUIRE(decoder.step(file, true, {}, 0).error_if()->field_ == field::work);
}

TEST_CASE("Brotli writer supports all windows and chooses compressed or stored blocks", "[brotli]")
{
  buffer plain(1024, std::byte{ 42 });
  for (unsigned exponent = 10; exponent <= 24; ++exponent) {
    for (bool const compressed : { false, true }) {
      brotli::encode_options options{
        .block_size_ = 512, .max_input_bytes_ = plain.size(), .window_bits_ = exponent, .compressed_ = compressed
      };
      sink output;
      auto const result = brotli::encode(source{ .input_ = plain }, output, options);
      REQUIRE(result.has_value());
      REQUIRE(result.value_if()->blocks_ == 3);
      REQUIRE(result.value_if()->frames_ == 1);
      REQUIRE(result.value_if()->input_bytes_ == plain.size());
      REQUIRE(result.value_if()->output_bytes_ == output.output_.size());
      REQUIRE((output.output_.size() < plain.size()) == compressed);
      auto const seen = observe(output.output_, { .max_window_bits_ = exponent, .max_trees_ = 1 });
      REQUIRE(seen.progress_.complete_);
      REQUIRE(seen.progress_.blocks_ == 3);
      REQUIRE(seen.data_ == plain);
      options.max_output_bytes_ = output.output_.size();
      sink fragmented;
      REQUIRE(
        brotli::encode(source{ .input_ = plain, .page_ = 99, .separate_ = true }, fragmented, options).has_value());
      REQUIRE(fragmented.output_ == output.output_);
      --options.max_output_bytes_;
      REQUIRE(
        brotli::encode(source{ .input_ = plain }, sink{}, options).error_if()->code_ == errc::output_limit_exceeded);
      --options.max_input_bytes_;
      REQUIRE(
        brotli::encode(source{ .input_ = plain }, sink{}, options).error_if()->code_ == errc::input_limit_exceeded);
    }
  }
  sink output;
  auto const empty = brotli::encode(source{ .input_ = {} }, output, { .max_input_bytes_ = 0, .window_bits_ = 16 });
  REQUIRE(empty.has_value());
  REQUIRE(empty.value_if()->blocks_ == 1);
  REQUIRE(output.output_ == octets({ 6 }));
}

TEST_CASE("Brotli writer stops on I/O failures and preserves the cancelled prefix", "[brotli]")
{
  buffer plain(512, std::byte{ 42 });
  for (auto options : { brotli::encode_options{ .block_size_ = 0 },
         brotli::encode_options{ .block_size_ = 65537 },
         brotli::encode_options{ .window_bits_ = 9 },
         brotli::encode_options{ .window_bits_ = 25 } }) {
    REQUIRE(brotli::encode(source{ .input_ = plain }, sink{}, options).error_if()->code_ == errc::invalid_argument);
  }
  auto failed = [](std::span<std::byte>) -> dacoexec::read_result { return { .failed_ = true }; };
  REQUIRE(brotli::encode(failed, sink{}).error_if()->code_ == errc::io_error);
  sink complete;
  REQUIRE(brotli::encode(source{ .input_ = plain }, complete).has_value());
  REQUIRE(complete.calls_ == 2);
  for (std::size_t call = 1; call <= complete.calls_; ++call) {
    sink output{ .output_ = {}, .fail_ = call };
    auto const result = brotli::encode(source{ .input_ = plain }, output);
    REQUIRE(result.error_if()->code_ == errc::io_error);
    REQUIRE(output.calls_ == call);
    REQUIRE(std::ranges::equal(output.output_, bytes(complete.output_).first(output.output_.size())));
  }
  std::stop_source stop;
  auto token = stop.get_token();
  sink output;
  auto write = [&](bytes part) -> dacoexec::write_result {
    auto const accepted = output(part);
    stop.request_stop();
    token = {};
    return accepted;
  };
  auto const result = brotli::encode(source{ .input_ = plain }, write, {}, token);
  REQUIRE(result.has_value());
  REQUIRE(result.value_if()->status_ == dacoexec::encode_status::cancelled);
  REQUIRE(result.value_if()->input_bytes_ == plain.size());
  REQUIRE(result.value_if()->output_bytes_ == output.output_.size());
  REQUIRE(output.calls_ == 1);
  REQUIRE(std::ranges::equal(output.output_, bytes(complete.output_).first(output.output_.size())));
}

// NOLINTEND(cppcoreguidelines-avoid-magic-numbers,readability-magic-numbers)
}// namespace
