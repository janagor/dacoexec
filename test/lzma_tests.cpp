#include "cmake/strict/lzma_cases.hpp"
#include "support/archive_schedules.hpp"
#include "support/lzma_schedules.hpp"
#include "support/stream_tests.hpp"
#include <algorithm>
#include <array>
#include <catch2/catch_test_macros.hpp>
#include <cstddef>
#include <cstdint>
#include <dacoexec/decoder.hpp>
#include <dacoexec/detail/lzma/model.hpp>
#include <dacoexec/detail/lzma/range.hpp>
#include <dacoexec/detail/lzma/trees.hpp>
#include <dacoexec/detail/support/endian.hpp>
#include <dacoexec/encoder.hpp>
#include <dacoexec/errc.hpp>
#include <dacoexec/lzma.hpp>
#include <dacoexec/result.hpp>
#include <initializer_list>
#include <limits>
#include <optional>
#include <span>
#include <stop_token>
#include <vector>

namespace {
namespace lzma = dacoexec::lzma;
namespace wire = dacoexec::detail::lzma;
namespace test = dacoexec::test;
using dacoexec::errc;
using dacoexec::field;
using dacoexec::step_status;
using bytes = std::span<std::byte const>;
using buffer = std::vector<std::byte>;

// NOLINTBEGIN(cppcoreguidelines-avoid-magic-numbers,readability-magic-numbers) Fixture offsets, property fields and
// work quotas.
constexpr lzma::limits small{ .max_dictionary_bytes_ = 4096 };

using test::stream::source;
using test::stream::sink;

auto observe(bytes input, lzma::limits limits = small, std::size_t split = 0) -> test::stream::observation
{ return test::stream::observe<lzma::decoder>(input, limits, split); }

auto diagnostic(test::stream::observation const &seen) -> dacoexec::failure
{
  if (seen.failure_) { return *seen.failure_; }
  FAIL("Unexpected LZMA success");
}

auto rejected(bytes input, lzma::limits policy = small) -> dacoexec::failure
{ return diagnostic(observe(input, policy)); }

TEST_CASE("LZMA strict sessions reuse dirty unaligned scratch", "[lzma]")
{
  REQUIRE(test::lzma_checks() == 0);
  auto const file = test::lzma_fixture();
  REQUIRE(test::check_lzma_input(file));
  REQUIRE(test::check_lzma_input(bytes(file).subspan(13)));
}

TEST_CASE("LZMA properties and workspace budgets fail before the range stream", "[lzma]")
{
  lzma::decoder stream;
  constexpr auto size = lzma::decoder::workspace_size(small);
  std::array<std::byte, size> scratch{};
  REQUIRE(size == 4096 + (2 * (1846 + (16 * 768))));
  auto policy = small;
  policy.max_context_bits_ = 13;
  REQUIRE(stream.workspace_size(policy) == 0);
  REQUIRE(stream.reset(policy, scratch).error_if()->field_ == field::limits);
  policy = small;
  policy.max_dictionary_bytes_ = std::numeric_limits<std::size_t>::max();
  REQUIRE(stream.workspace_size(policy) == 0);
  REQUIRE(stream.reset(policy, scratch).error_if()->code_ == errc::numeric_overflow);
  for (auto limit : { 0U, 4095U }) {
    policy.max_dictionary_bytes_ = limit;
    REQUIRE(stream.workspace_size(policy) == 0);
    REQUIRE(stream.reset(policy, scratch).error_if()->field_ == field::limits);
  }
  policy = small;
  for (auto props : { lzma::properties{ .dictionary_size_ = 4096, .lc_ = 9, .lp_ = 0, .pb_ = 2 },
         lzma::properties{ .dictionary_size_ = 4096, .lc_ = 3, .lp_ = 5, .pb_ = 0 },
         lzma::properties{ .dictionary_size_ = 4096, .lc_ = 3, .lp_ = 0, .pb_ = 5 },
         lzma::properties{ .dictionary_size_ = 4095, .lc_ = 3, .lp_ = 0, .pb_ = 2 } }) {
    policy.raw_ = lzma::raw_stream{ .properties_ = props };
    REQUIRE(stream.reset(policy, scratch).error_if()->code_ == errc::invalid_argument);
  }
  policy.raw_ = lzma::raw_stream{ .properties_ = { .dictionary_size_ = 4096 } };
  policy.marker_ = lzma::end_marker::forbidden;
  REQUIRE(stream.reset(policy, scratch).error_if()->field_ == field::plain_size);
  policy.raw_.reset();
  REQUIRE(rejected(test::lzma_fixture(), policy).field_ == field::plain_size);
  auto header = test::lzma_fixture();
  header.at(0) = std::byte{ 225 };
  REQUIRE(rejected(header) == dacoexec::failure{ errc::invalid_archive, field::flags, 0 });
  header.at(0) = std::byte{ 224 };
  REQUIRE(rejected(header) == dacoexec::failure{ errc::capacity_exceeded, field::flags, 0 });
  header = test::lzma_fixture();
  header.at(1) = std::byte{ 1 };
  REQUIRE(rejected(header) == dacoexec::failure{ errc::capacity_exceeded, field::dictionary, 8 });
  REQUIRE(observe(header).progress_.input_bytes_ == 13);
  header.at(1) = std::byte{};
  header.at(2) = std::byte{};
  REQUIRE(observe(header).progress_.complete_);
}

TEST_CASE("LZMA independent frame truncations and corruption agree at every split", "[lzma]")
{
  auto file = test::lzma_fixture();
  auto const valid = observe(file);
  REQUIRE(valid.progress_.complete_);
  REQUIRE(valid.progress_.input_bytes_ == 31);
  REQUIRE(valid.progress_.delivered_bytes_ == 520);
  REQUIRE(valid.progress_.verified_bytes_ == 0);
  for (std::size_t count = 0; count < file.size(); ++count) {
    auto const error = rejected(bytes(file).first(count));
    REQUIRE(error == dacoexec::failure{ errc::truncated_input, field::input, count * 8 });
  }
  for (std::size_t split = 0; split <= file.size(); ++split) { REQUIRE(observe(file, small, split) == valid); }
  file.back() ^= std::byte{ 1 };
  auto const invalid = observe(file);
  REQUIRE(diagnostic(invalid).field_ == field::end_of_stream);
  REQUIRE_FALSE(diagnostic(invalid).has_offset_);
  for (std::size_t split = 0; split <= file.size(); ++split) { REQUIRE(observe(file, small, split) == invalid); }
  file.at(13) = std::byte{ 1 };
  REQUIRE(rejected(file) == dacoexec::failure{ errc::invalid_payload, field::entropy_state, 104 });
  file.at(13) = std::byte{};
  std::ranges::fill(std::span(file).subspan(14, 4), std::byte{ 255 });
  REQUIRE(rejected(file) == dacoexec::failure{ errc::invalid_payload, field::entropy_state, 112 });
}

TEST_CASE("LZMA exact input and output limits distinguish unavailable match history", "[lzma]")
{
  auto file = test::lzma_fixture();
  auto policy = small;
  policy.max_input_bytes_ = file.size();
  policy.max_output_bytes_ = 520;
  REQUIRE(observe(file, policy).progress_.complete_);
  for (auto size : { 0U, 12U, 17U, 30U }) {
    policy.max_input_bytes_ = size;
    auto const short_input = observe(file, policy);
    REQUIRE(diagnostic(short_input).code_ == errc::input_limit_exceeded);
    REQUIRE(short_input.progress_.input_bytes_ == size);
  }
  policy.max_input_bytes_ = file.size();
  for (auto size : { 0U, 519U }) {
    policy.max_output_bytes_ = size;
    auto const short_output = observe(file, policy);
    REQUIRE(diagnostic(short_output).code_ == errc::output_limit_exceeded);
    REQUIRE(short_output.progress_.reserved_bytes_ <= size);
  }
  auto const stored = dacoexec::detail::support::write_le(std::uint64_t{ 520 });
  std::ranges::copy(stored, std::span(file).subspan(5).begin());
  REQUIRE(rejected(file, policy) == dacoexec::failure{ errc::output_limit_exceeded, field::plain_size, 40 });
  auto const valid = observe(file);
  REQUIRE(valid.progress_.complete_);
  for (auto value : { 7U, 9U }) {
    file.at(5) = static_cast<std::byte>(value);
    REQUIRE(rejected(file) == dacoexec::failure{ errc::invalid_payload, field::plain_size, 40 });
  }
  // 1100 selects a one-byte short repeat with no preceding literal.
  file = test::lzma_fixture();
  file.at(14) = std::byte{ 0xc0 };
  REQUIRE(rejected(file).field_ == field::match_distance);
}

TEST_CASE("LZMA range normalization preserves probabilities until the full command arrives", "[lzma]")
{
  std::array<std::byte, wire::probability_bytes(3)> storage{};
  std::array<std::byte, 4096> history{};
  wire::model state;
  state.reset_dictionary(history);
  state.reset_state({}, storage);
  state.probabilities_.initialize(0, storage.size());
  auto const file = test::lzma_fixture();
  wire::range_decoder range;
  REQUIRE(range.start(bytes(file).subspan<13, 5>(), 104).has_value());
  REQUIRE(range.interval_.code_ == 0x20908476U);
  auto const initial = storage;
  wire::command item;
  bytes empty;
  auto const stalled = range.next(state, empty, item);
  REQUIRE(stalled.has_value());
  REQUIRE_FALSE(*stalled.value_if());
  REQUIRE(initial == storage);
  REQUIRE(range.interval_.code_ == 0x20908476U);
  auto data = bytes(file).subspan(18);
  auto const decoded = range.next(state, data, item);
  REQUIRE(*decoded.value_if());
  REQUIRE(item.literal_ == std::byte{ 'A' });
  REQUIRE(state.probabilities_.read(wire::is_match) == 1056);
  REQUIRE(state.probabilities_.read(wire::literals + 1) == 1056);
  REQUIRE(state.probabilities_.read(wire::literals + 2) == 992);
  state.push(item.literal_);
  REQUIRE(state.literal_base() == wire::literals + (2 * wire::literal_stride));
  state.reset_state({}, storage);
  REQUIRE(state.history_.available() == 1);
  REQUIRE(state.position_state() == 1);
  state.reset_dictionary(history);
  REQUIRE(state.history_.available() == 0);
  REQUIRE(state.position_state() == 0);
}

TEST_CASE("LZMA repeat selection rotates all four slots and restores literal state", "[lzma]")
{
  wire::context state{ .recent_ = { 1, 4, 8, 16 } };
  state.promote(3);
  REQUIRE(state.recent_ == std::array<std::uint32_t, 4>{ 16, 1, 4, 8 });
  state.promote(2);
  REQUIRE(state.recent_ == std::array<std::uint32_t, 4>{ 4, 16, 1, 8 });
  state.promote(1);
  state.promote(0);
  REQUIRE(state.recent_ == std::array<std::uint32_t, 4>{ 16, 4, 1, 8 });
  state.match();
  REQUIRE(state.state_ == 7);
  state.repeat(false);
  REQUIRE(state.state_ == 11);
  state.literal();
  REQUIRE(state.state_ == 5);
  state.literal();
  REQUIRE(state.state_ == 2);
  state.repeat(true);
  REQUIRE(state.state_ == 9);
  state.literal();
  REQUIRE(state.state_ == 6);
  REQUIRE(wire::slot_of(0) == 0);
  REQUIRE(wire::slot_of(4) == 4);
  REQUIRE(wire::slot_of(127) == 13);
  REQUIRE(wire::slot_of(128) == 14);
  REQUIRE(wire::slot_of(wire::end_distance) == 63);
}

TEST_CASE("LZMA known and unknown lengths apply explicit marker policies", "[lzma]")
{
  auto policy = small;
  policy.raw_ = lzma::raw_stream{ .properties_ = { .dictionary_size_ = 4096 }, .size_ = 3 };
  // lc=3 lp=0 pb=2, markerless range flush for abc. Cross-read with liblzma.
  std::array<std::byte, 8> const bare{ std::byte{ 0 },
    std::byte{ 0x30 },
    std::byte{ 0x98 },
    std::byte{ 0x88 },
    std::byte{ 0x90 },
    std::byte{ 0x77 },
    std::byte{ 0x4e },
    std::byte{ 0xa0 } };
  auto const seen = observe(bare, policy);
  REQUIRE(seen.progress_.complete_);
  REQUIRE(seen.data_ == buffer{ std::byte{ 'a' }, std::byte{ 'b' }, std::byte{ 'c' } });
  policy.marker_ = lzma::end_marker::required;
  REQUIRE(rejected(bare, policy) == dacoexec::failure{ errc::truncated_input, field::input, 64 });
  policy.marker_ = lzma::end_marker::forbidden;
  REQUIRE(observe(bare, policy) == seen);
  auto const file = test::lzma_fixture();
  auto const raw = bytes(file).subspan(13);
  policy.raw_->size_ = 520;
  REQUIRE(rejected(raw, policy).field_ == field::end_of_stream);
  policy.marker_ = lzma::end_marker::required;
  REQUIRE(observe(raw, policy).progress_.complete_);
  policy.raw_->size_.reset();
  // Both liblzma and 7-Zip terminate on the sentinel distance even when the length is three.
  std::array<unsigned char, 10> const odd{ 0, 0x87, 0xff, 0xfb, 0xff, 0xff, 0xc0, 0, 0, 0 };
  REQUIRE(observe(std::as_bytes(std::span(odd)), policy).progress_.complete_);
  auto suffix = buffer(raw.begin(), raw.end());
  suffix.push_back(std::byte{});
  REQUIRE(rejected(suffix, policy) == dacoexec::failure{ errc::invalid_payload, field::end_of_stream, raw.size() * 8 });
}

TEST_CASE("LZMA long overlapping matches pause on output pressure and work limits", "[lzma]")
{
  auto const file = test::lzma_fixture();
  lzma::decoder stream;
  auto scratch = test::replay_storage(stream.workspace_size(small));
  REQUIRE(stream.reset(small, scratch).has_value());
  std::array<std::byte, 520> page{};
  auto input = bytes(file);
  auto const step = stream.step(input, true, std::span(page).first(4), 100);
  REQUIRE(*step.value_if() == step_status::need_output);
  REQUIRE(stream.progress().reserved_bytes_ == 277);
  REQUIRE(stream.progress().decoded_bytes_ == 4);
  input = input.subspan(stream.progress().consumed_);
  auto const slice = stream.step(input, true, std::span(page).subspan(4), 1);
  REQUIRE(*slice.value_if() == step_status::yielded);
  REQUIRE(stream.progress().written_ == 64);
  REQUIRE(stream.progress().consumed_ == 0);
  REQUIRE(stream.progress().delivered_bytes_ == 68);
  REQUIRE(stream.cancel().has_value());
  REQUIRE(stream.step(input, true, page, 1).error_if()->code_ == errc::invalid_state);
  REQUIRE(stream.reset(small, scratch).has_value());
  REQUIRE(stream.step(file, true, page, 0).error_if()->field_ == field::work);
}

TEST_CASE("LZMA writer streams short reads through one raw or framed range coder", "[lzma]")
{
  buffer input;
  for (unsigned i = 0; i < 8192; ++i) { input.push_back(static_cast<std::byte>(i)); }
  for (bool const raw : { true, false }) {
    for (bool const marker : { false, true }) {
      lzma::encode_options options{ .block_size_ = 257,
        .max_input_bytes_ = input.size(),
        .properties_ = { .dictionary_size_ = 4096, .lc_ = 2, .lp_ = 1, .pb_ = 3 },
        .size_ = input.size(),
        .raw_ = raw,
        .end_marker_ = marker };
      sink output;
      auto const result = lzma::encode(source{ .input_ = input }, output, options);
      REQUIRE(result.has_value());
      REQUIRE(result.value_if()->frames_ == 1);
      REQUIRE(result.value_if()->blocks_ == 32);
      REQUIRE(result.value_if()->input_bytes_ == input.size());
      REQUIRE(result.value_if()->output_bytes_ == output.output_.size());
      REQUIRE(output.output_.size() < 512);
      auto policy = small;
      policy.marker_ = marker ? lzma::end_marker::required : lzma::end_marker::forbidden;
      if (raw) { policy.raw_ = lzma::raw_stream{ .properties_ = options.properties_, .size_ = options.size_ }; }
      auto const observed = observe(output.output_, policy);
      REQUIRE(observed.progress_.complete_);
      REQUIRE(observed.data_ == input);
      options.max_output_bytes_ = output.output_.size();
      sink other;
      auto const fragmented = lzma::encode(source{ .input_ = input, .page_ = 99, .separate_ = true }, other, options);
      REQUIRE(fragmented.has_value());
      REQUIRE(other.output_ == output.output_);
      --options.max_output_bytes_;
      auto const short_output = lzma::encode(source{ .input_ = input }, sink{}, options);
      REQUIRE(short_output.error_if()->code_ == errc::output_limit_exceeded);
      --options.max_input_bytes_;
      auto const short_input = lzma::encode(source{ .input_ = input }, sink{}, options);
      REQUIRE(short_input.error_if()->code_ == errc::input_limit_exceeded);
    }
  }
}

TEST_CASE("LZMA maximum context table and minimal dictionary fit caller budgets", "[lzma]")
{
  constexpr lzma::properties props{ .dictionary_size_ = 4096, .lc_ = 8, .lp_ = 4, .pb_ = 4 };
  static_assert(wire::pack(props) == std::byte{ 224 });
  auto policy = small;
  policy.max_context_bits_ = 12;
  buffer input(256);
  for (unsigned i = 0; i < input.size(); ++i) { input.at(i) = static_cast<std::byte>(255 - i); }
  sink output;
  auto const encoded = lzma::encode(source{ .input_ = input }, output, { .properties_ = props });
  REQUIRE(encoded.has_value());
  REQUIRE(observe(output.output_, policy).data_ == input);
  --policy.max_context_bits_;
  REQUIRE(rejected(output.output_, policy).code_ == errc::capacity_exceeded);
}

TEST_CASE("LZMA writer validates properties, size and EOF before certifying completion", "[lzma]")
{
  buffer input(1);
  auto reject = [&](lzma::encode_options options) -> field {
    auto const result = lzma::encode(source{ .input_ = input }, sink{}, options);
    REQUIRE_FALSE(result.has_value());
    return result.error_if()->field_;
  };
  REQUIRE(reject({ .block_size_ = 0 }) == field::limits);
  REQUIRE(reject({ .block_size_ = 65537 }) == field::limits);
  REQUIRE(reject({ .properties_ = { 4096, 3, 5, 0 } }) == field::flags);
  REQUIRE(reject({ .properties_ = { 4095, 3, 0, 2 } }) == field::flags);
  REQUIRE(reject({ .size_ = 0 }) == field::plain_size);
  REQUIRE(reject({ .size_ = 2 }) == field::plain_size);
  REQUIRE(reject({ .size_ = wire::unknown }) == field::plain_size);
  REQUIRE(reject({ .end_marker_ = false }) == field::plain_size);
  auto stalled = [](std::span<std::byte>) -> dacoexec::read_result { return {}; };
  auto const no_progress = lzma::encode(stalled, sink{});
  REQUIRE(no_progress.error_if()->code_ == errc::invalid_argument);
  auto failed = [](std::span<std::byte>) -> dacoexec::read_result { return { .failed_ = true }; };
  auto const read_failure = lzma::encode(failed, sink{});
  REQUIRE(read_failure.error_if()->code_ == errc::io_error);
  sink empty;
  auto const encoded = lzma::encode(
    source{ .input_ = {} }, empty, { .properties_ = { .dictionary_size_ = 4096 }, .size_ = 0, .end_marker_ = false });
  REQUIRE(encoded.has_value());
  REQUIRE(empty.output_.size() == 18);
  auto zero = small;
  zero.max_output_bytes_ = 0;
  REQUIRE(observe(empty.output_, zero).progress_.complete_);
}

TEST_CASE("LZMA writer stops on short calls and keeps its cancellation token stable", "[lzma]")
{
  buffer input(512, std::byte{ 42 });
  sink complete;
  auto const encoded = lzma::encode(source{ .input_ = input }, complete);
  REQUIRE(encoded.has_value());
  REQUIRE(complete.calls_ >= 2);
  for (std::size_t call = 1; call <= complete.calls_; ++call) {
    sink output{ .output_ = {}, .fail_ = call };
    auto const failed = lzma::encode(source{ .input_ = input }, output);
    REQUIRE(failed.error_if()->code_ == errc::io_error);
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
  auto const cancelled = lzma::encode(source{ .input_ = input }, write, {}, token);
  REQUIRE(cancelled.has_value());
  REQUIRE(cancelled.value_if()->status_ == dacoexec::encode_status::cancelled);
  REQUIRE(cancelled.value_if()->input_bytes_ == 0);
  REQUIRE(cancelled.value_if()->output_bytes_ == 13);
  REQUIRE(output.calls_ == 1);
  REQUIRE(std::ranges::equal(output.output_, bytes(complete.output_).first(13)));
}

// NOLINTEND(cppcoreguidelines-avoid-magic-numbers,readability-magic-numbers)
}// namespace
