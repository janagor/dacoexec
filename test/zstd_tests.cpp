#include "cmake/strict/zstd_cases.hpp"
#include "support/archive_schedules.hpp"
#include "support/zstd_schedules.hpp"
#include <algorithm>
#include <array>
#include <catch2/catch_test_macros.hpp>
#include <cstddef>
#include <dacoexec/decoder.hpp>
#include <dacoexec/detail/lz/history.hpp>
#include <dacoexec/detail/support/xxh64.hpp>
#include <dacoexec/detail/zstd/sequences.hpp>
#include <dacoexec/encoder.hpp>
#include <dacoexec/errc.hpp>
#include <dacoexec/result.hpp>
#include <dacoexec/zstd.hpp>
#include <initializer_list>
#include <limits>
#include <optional>
#include <span>
#include <stop_token>
#include <string_view>
#include <vector>

namespace {
namespace zstd = dacoexec::zstd;
namespace wire = dacoexec::detail::zstd;
namespace test = dacoexec::test;
using dacoexec::errc;
using dacoexec::field;
using dacoexec::step_status;
using bytes = std::span<std::byte const>;
using buffer = std::vector<std::byte>;

// NOLINTBEGIN(cppcoreguidelines-avoid-magic-numbers,readability-magic-numbers) Wire fixtures, checksums and quotas.
auto packet(std::initializer_list<unsigned> values) -> buffer
{
  buffer data;
  for (auto value : values) { data.push_back(static_cast<std::byte>(value)); }
  return data;
}

struct observation
{
  buffer data_;
  dacoexec::decode_progress progress_{};
  std::optional<dacoexec::failure> failure_;
  auto operator==(observation const &) const -> bool = default;
};

auto observe(bytes input, zstd::limits limits = { .max_window_bytes_ = 131072 }, std::size_t split = 0) -> observation
{
  observation seen;
  zstd::decoder stream;
  auto const scratch = test::replay_storage(stream.workspace_size(limits));
  REQUIRE(stream.reset(limits, scratch).has_value());
  std::array<std::byte, 13> output{};
  auto pending = input.first(split);
  bool final = split == input.size();
  for (std::size_t calls = 0; calls < 100000; ++calls) {
    auto const step =
      stream.step(pending, final, calls % 3 == 0 ? std::span<std::byte>{} : std::span<std::byte>(output), 1);
    auto progress = stream.progress();
    pending = pending.subspan(progress.consumed_);
    auto const part = bytes(output).first(progress.written_);
    seen.data_.insert(seen.data_.end(), part.begin(), part.end());
    if (auto const *error = step.error_if()) {
      seen.failure_ = *error;
    } else if (*step.value_if() == step_status::need_input) {
      REQUIRE(pending.empty());
      REQUIRE_FALSE(final);
      pending = input.subspan(split);
      final = true;
    }
    if (seen.failure_ || progress.complete_) {
      progress.consumed_ = 0;
      progress.written_ = 0;
      seen.progress_ = progress;
      return seen;
    }
  }
  FAIL("Zstandard decoder failed to terminate");
}

auto rejected(bytes input, zstd::limits limits = { .max_window_bytes_ = 131072 }) -> dacoexec::failure
{
  if (auto error = observe(input, limits).failure_) { return *error; }
  FAIL("Unexpected Zstandard success");
}

TEST_CASE("Zstandard strict sessions accept checksummed matches with fixed storage", "[zstd]")
{ REQUIRE(test::zstd_checks() == 0); }

TEST_CASE("XXH64 matches independent vectors across stripe boundaries and every split", "[zstd]")
{
  using dacoexec::detail::support::xxh64;
  xxh64 empty;
  REQUIRE(empty.digest() == 0xef46db3751d8e999ULL);
  constexpr std::string_view text = "abc";
  empty.update(std::as_bytes(std::span(text)));
  REQUIRE(empty.digest() == 0x44bc2cf5ad770999ULL);
  std::array<std::byte, 256> data{};
  for (unsigned i = 0; i < data.size(); ++i) { data.at(i) = static_cast<std::byte>(i); }
  for (std::size_t split = 0; split <= data.size(); ++split) {
    xxh64 hash;
    hash.update(bytes(data).first(split));
    hash.update({});
    hash.update(bytes(data).subspan(split));
    REQUIRE(hash.digest() == 0x1facbe8406cd904bULL);
  }
  xxh64 single;
  for (auto const &value : data) { single.update(bytes(&value, 1)); }
  REQUIRE(single.digest() == 0x1facbe8406cd904bULL);
}

TEST_CASE("Zstandard history permits overlap and split copies at maximum distance and forgets dirty storage", "[zstd]")
{
  std::array<std::byte, 4> ring{};
  std::array<std::byte, 9> output{};
  dacoexec::detail::lz::history history;
  history.reset(ring);
  REQUIRE_FALSE(history.contains(1));
  for (unsigned value = 1; value <= 4; ++value) { history.push(static_cast<std::byte>(value)); }
  REQUIRE_FALSE(history.copy(0, output).has_value());
  REQUIRE_FALSE(history.copy(5, output).has_value());
  REQUIRE(history.copy(4, std::span(output).first(3)).has_value());
  REQUIRE(history.copy(4, std::span(output).subspan(3)).has_value());
  REQUIRE(std::ranges::equal(output, packet({ 1, 2, 3, 4, 1, 2, 3, 4, 1 })));
  REQUIRE(history.copy(1, output).has_value());
  REQUIRE(std::ranges::all_of(output, [](std::byte value) -> bool { return value == std::byte{ 1 }; }));
  history.reset(ring);
  REQUIRE(history.available() == 0);
  REQUIRE_FALSE(history.copy(1, output).has_value());
}

TEST_CASE("Zstandard repeat offsets rotate and shift zero-literal codes", "[zstd]")
{
  wire::offsets repeated;
  REQUIRE(repeated.resolve(1, false) == 1);
  REQUIRE(repeated.resolve(1, true) == 4);
  REQUIRE(repeated.resolve(2, true) == 8);
  REQUIRE(repeated.resolve(3, true) == 7);
  REQUIRE(repeated.resolve(2, false) == 8);
  REQUIRE(repeated.resolve(3, false) == 4);
  REQUIRE(repeated.resolve(1114, false) == 1111);
  REQUIRE(repeated.resolve(1, false) == 1111);
  wire::offsets initial;
  REQUIRE(initial.resolve(3, true) == 0);
}

TEST_CASE("Zstandard truncations, split pages and checksum failures agree on physical offsets", "[zstd]")
{
  auto file = test::zstd_fixture();
  zstd::limits const limits{
    .max_output_bytes_ = 520, .max_input_bytes_ = 25, .max_window_bytes_ = 520, .max_frames_ = 1, .max_blocks_ = 1
  };
  for (std::size_t length = 0; length < file.size(); ++length) {
    auto const error = rejected(bytes(file).first(length), limits);
    REQUIRE(error.code_ == errc::truncated_input);
    REQUIRE(error.has_offset_);
    REQUIRE(error.bit_offset_ == length * 8ULL);
  }
  for (bool const damaged : { false, true }) {
    if (damaged) { file.back() ^= std::byte{ 1 }; }
    auto const expected = observe(file, limits, file.size());
    REQUIRE(expected.progress_.input_bytes_ == file.size());
    REQUIRE(expected.progress_.delivered_bytes_ == 520);
    REQUIRE(expected.progress_.verified_bytes_ == (damaged ? 0U : 520U));
    REQUIRE(expected.progress_.blocks_ == 1);
    REQUIRE(expected.progress_.frames_ == (damaged ? 0U : 1U));
    if (damaged) {
      REQUIRE(expected.failure_ == dacoexec::failure{ errc::checksum_mismatch, field::checksum, 168 });
    } else {
      REQUIRE_FALSE(expected.failure_);
    }
    for (std::size_t split = 0; split <= file.size(); ++split) { REQUIRE(observe(file, limits, split) == expected); }
    REQUIRE(test::check_zstd_input(file));
  }
}

TEST_CASE("Zstandard frame and block limits reject one-short budgets and overflowing workspaces", "[zstd]")
{
  auto const file = test::zstd_fixture();
  REQUIRE(rejected(file, { .max_output_bytes_ = 519 }).code_ == errc::output_limit_exceeded);
  REQUIRE(rejected(file, { .max_input_bytes_ = 24 }).code_ == errc::input_limit_exceeded);
  REQUIRE(rejected(file, { .max_window_bytes_ = 519 }).field_ == field::window);
  REQUIRE(rejected(file, { .max_frames_ = 0 }).field_ == field::frame_count);
  REQUIRE(rejected(file, { .max_blocks_ = 0 }).field_ == field::block_count);
  zstd::limits const overflow{ .max_window_bytes_ = std::numeric_limits<std::size_t>::max() };
  zstd::decoder decoder;
  REQUIRE(decoder.workspace_size(overflow) == 0);
  auto const failed = decoder.reset(overflow, {});
  REQUIRE(failed.error_if()->code_ == errc::numeric_overflow);
  auto const empty = packet({ 0x28, 0xb5, 0x2f, 0xfd, 0x20, 0, 1, 0, 0 });
  REQUIRE_FALSE(observe(empty, { .max_output_bytes_ = 0, .max_window_bytes_ = 0 }).failure_);
  auto const skip = packet({ 0x50, 0x2a, 0x4d, 0x18, 2, 0, 0, 0, 42, 2 });
  REQUIRE_FALSE(observe(skip, { .max_window_bytes_ = 0, .max_metadata_bytes_ = 2 }).failure_);
  REQUIRE(rejected(skip, { .max_window_bytes_ = 0, .max_metadata_bytes_ = 1 }).field_ == field::extra);
}

TEST_CASE("Zstandard rejects reserved fields and nonzero dictionaries before consuming a block", "[zstd]")
{
  auto file = packet({ 0x28, 0xb5, 0x2f, 0xfd, 0x21, 0, 1, 9, 0, 0, 0x41 });
  REQUIRE_FALSE(observe(file).failure_);
  file.at(5) = std::byte{ 1 };
  REQUIRE(rejected(file) == dacoexec::failure{ errc::unsupported_coder, field::dictionary, 40 });
  file.at(4) = std::byte{ 0x28 };
  REQUIRE(rejected(file) == dacoexec::failure{ errc::invalid_archive, field::reserved, 35 });
  file.at(4) = std::byte{ 0x20 };
  file.at(7) = std::byte{};
  file.at(6) = std::byte{ 7 };
  REQUIRE(rejected(file) == dacoexec::failure{ errc::invalid_payload, field::block_type, 49 });
  file.at(6) = std::byte{ 17 };
  REQUIRE(rejected(file) == dacoexec::failure{ errc::invalid_payload, field::payload_size, 51 });
  file.at(6) = std::byte{ 1 };
  REQUIRE(rejected(file).field_ == field::plain_size);
}

TEST_CASE("Zstandard linked sequence tables persist across blocks and reset at frame boundaries", "[zstd]")
{
  // Two blocks with a four-literal prefix and a four-byte match. The
  // second block reuses all three one-symbol tables from the first.
  auto const first = packet({ 0x28, 0xb5, 0x2f, 0xfd, 0x20, 16, 92, 0, 0, 32, 65, 66, 67, 68, 1, 84, 4, 2, 1, 7 });
  auto const second = packet({ 69, 0, 0, 32, 69, 70, 71, 72, 1, 252, 7 });
  auto file = first;
  file.insert(file.end(), second.begin(), second.end());
  auto const decoded = observe(file);
  REQUIRE_FALSE(decoded.failure_);
  constexpr std::string_view text = "ABCDABCDEFGHEFGH";
  REQUIRE(std::ranges::equal(decoded.data_, std::as_bytes(std::span(text))));
  REQUIRE(decoded.progress_.blocks_ == 2);
  REQUIRE(decoded.progress_.verified_bytes_ == 0);
  auto const header = bytes(first).first(6);
  file.insert(file.end(), header.begin(), header.end());
  file.insert(file.end(), second.begin(), second.end());
  REQUIRE(rejected(file).field_ == field::entropy_state);
}

TEST_CASE("Zstandard direct Huffman weights and treeless streams terminate exactly", "[zstd]")
{
  auto file = packet(
    { 0x28, 0xb5, 0x2f, 0xfd, 0x20, 32, 76, 0, 0, 2, 65, 1, 128, 16, 85, 85, 1, 0, 61, 0, 0, 3, 193, 0, 85, 85, 1, 0 });
  auto const decoded = observe(file);
  REQUIRE_FALSE(decoded.failure_);
  REQUIRE(decoded.data_.size() == 32);
  for (unsigned i = 0; i < 32; ++i) { REQUIRE(decoded.data_.at(i) == static_cast<std::byte>(i % 2)); }
  auto damaged = file;
  damaged.at(16) = std::byte{ 2 };
  REQUIRE(rejected(damaged).field_ == field::entropy_state);
  damaged = file;
  damaged.at(13) = std::byte{};
  REQUIRE(rejected(damaged).field_ == field::literal_tree);
  file.erase(file.begin() + 6, file.begin() + 18);
  REQUIRE(rejected(file).field_ == field::literal_tree);
}

TEST_CASE("Zstandard four-stream literals require at least six decoded symbols", "[zstd]")
{
  // Two direct weights, three 2-bit streams and a final empty stream.
  auto file = packet({ 0x28, 0xb5, 0x2f, 0xfd, 0, 0, 133, 0, 0, 0x66, 0, 3, 128, 16, 1, 0, 1, 0, 1, 0, 5, 5, 5, 1, 0 });
  auto const decoded = observe(file);
  REQUIRE_FALSE(decoded.failure_);
  REQUIRE(decoded.data_ == packet({ 0, 1, 0, 1, 0, 1 }));
  file.at(9) = std::byte{ 0x46 };
  std::ranges::fill(std::span(file).subspan(20, 4), std::byte{ 2 });
  REQUIRE(rejected(file).field_ == field::literal_length);
}

TEST_CASE("Zstandard backpressure and verified count stay independent of frame delivery", "[zstd]")
{
  auto const file = test::zstd_fixture();
  zstd::decoder stream;
  constexpr zstd::limits limits{ .max_window_bytes_ = 520 };
  std::array<std::byte, zstd::decoder::workspace_size(limits)> scratch{};
  REQUIRE(stream.reset(limits, scratch).has_value());
  auto const blocked = stream.step(file, true, {}, 256);
  REQUIRE(*blocked.value_if() == step_status::need_output);
  REQUIRE(stream.progress().decoded_bytes_ == 4);
  REQUIRE(stream.progress().reserved_bytes_ == 520);
  REQUIRE(stream.progress().delivered_bytes_ == 0);
  REQUIRE(stream.progress().verified_bytes_ == 0);
  std::array<std::byte, 520> page{};
  auto pending = bytes(file).subspan(stream.progress().consumed_);
  auto const partial = stream.step(pending, true, std::span(page).first(7), 256);
  REQUIRE(*partial.value_if() == step_status::need_output);
  REQUIRE(stream.progress().decoded_bytes_ == 520);
  REQUIRE(stream.progress().delivered_bytes_ == 7);
  REQUIRE(stream.progress().verified_bytes_ == 0);
  auto const end = stream.step(pending, true, std::span(page).subspan(7), 256);
  REQUIRE(*end.value_if() == step_status::done);
  REQUIRE(stream.progress().verified_bytes_ == 520);
  REQUIRE_FALSE(stream.cancel().has_value());
  REQUIRE(stream.reset(limits, scratch).has_value());
  REQUIRE_FALSE(stream.step(file, true, page, 0).has_value());
  REQUIRE(stream.reset(limits, scratch).has_value());
  REQUIRE(stream.step(file, true, page, 1).has_value());
  REQUIRE_FALSE(stream.step({}, true, page, 1).has_value());
}

TEST_CASE("Zstandard bounds frame-local history, block expansion and unchecked gaps", "[zstd]")
{
  auto const raw = packet({ 0x28, 0xb5, 0x2f, 0xfd, 0x20, 1, 9, 0, 0, 65 });
  auto const rle = packet({ 0x28, 0xb5, 0x2f, 0xfd, 0, 0, 27, 0, 0, 66 });
  auto const verified = test::zstd_fixture();
  buffer streams(verified.begin(), verified.end());
  streams.insert(streams.end(), raw.begin(), raw.end());
  streams.insert(streams.end(), rle.begin(), rle.end());
  streams.insert(streams.end(), verified.begin(), verified.end());
  auto const decoded = observe(streams);
  REQUIRE_FALSE(decoded.failure_);
  REQUIRE(decoded.data_.size() == 1044);
  REQUIRE(decoded.progress_.verified_bytes_ == 520);
  REQUIRE(decoded.progress_.frames_ == 4);
  REQUIRE(rejected(streams, { .max_window_bytes_ = 1024, .max_frames_ = 3 }).field_ == field::frame_count);
  REQUIRE(rejected(rle, { .max_output_bytes_ = 2, .max_window_bytes_ = 1024 }).code_ == errc::output_limit_exceeded);
  auto const outside = packet({ 0x28, 0xb5, 0x2f, 0xfd, 0, 0, 61, 0, 0, 0, 1, 84, 0, 2, 1, 4 });
  streams.insert(streams.end(), outside.begin(), outside.end());
  REQUIRE(rejected(streams).field_ == field::match_distance);
}

struct source
{
  bytes input_;
  std::size_t page_ = 1;
  bool separate_ = false;

  auto operator()(std::span<std::byte> destination) -> dacoexec::read_result
  {
    auto const size = std::min({ input_.size(), page_, destination.size() });
    std::ranges::copy(input_.first(size), destination.begin());
    input_ = input_.subspan(size);
    return { .count_ = size, .final_ = separate_ ? size == 0 : input_.empty() };
  }
};

struct sink
{
  buffer output_;
  std::size_t calls_{};
  std::size_t fail_{};

  auto operator()(bytes part) -> dacoexec::write_result
  {
    auto const accepted = part.first(part.size() - static_cast<unsigned>(++calls_ == fail_));
    output_.insert(output_.end(), accepted.begin(), accepted.end());
    return { .accepted_ = accepted.size() };
  }
};

TEST_CASE("Zstandard native writer uses compressed matches, raw fallback and independent checksum policy", "[zstd]")
{
  buffer input;
  for (unsigned i = 0; i < 512; ++i) { input.push_back(static_cast<std::byte>(i)); }
  for (auto const checksum : { true, false }) {
    zstd::encode_options options{ .block_size_ = 256, .max_input_bytes_ = input.size(), .checksum_ = checksum };
    source read{ .input_ = input };
    sink output;
    auto const encoded = zstd::encode(read, output, options);
    REQUIRE(encoded.has_value());
    REQUIRE(encoded.value_if()->frames_ == 1);
    REQUIRE(encoded.value_if()->blocks_ == 2);
    REQUIRE(encoded.value_if()->input_bytes_ == input.size());
    REQUIRE(encoded.value_if()->output_bytes_ == output.output_.size());
    REQUIRE(output.output_.at(6) == std::byte{ 0 });
    REQUIRE((output.output_.at(265) & std::byte{ 7 }) == std::byte{ 5 });
    auto const observed = observe(output.output_);
    REQUIRE_FALSE(observed.failure_);
    REQUIRE(observed.data_ == input);
    REQUIRE(observed.progress_.verified_bytes_ == (checksum ? input.size() : 0));
    options.max_output_bytes_ = output.output_.size();
    sink other;
    auto const fragmented = zstd::encode(source{ .input_ = input, .page_ = 77, .separate_ = true }, other, options);
    REQUIRE(fragmented.has_value());
    REQUIRE(other.output_ == output.output_);
    --options.max_output_bytes_;
    auto const short_output = zstd::encode(source{ .input_ = input }, sink{}, options);
    REQUIRE(short_output.error_if()->code_ == errc::output_limit_exceeded);
    --options.max_input_bytes_;
    auto const short_input = zstd::encode(source{ .input_ = input }, sink{}, options);
    REQUIRE(short_input.error_if()->code_ == errc::input_limit_exceeded);
  }
}

TEST_CASE("Zstandard writer rejects short calls, stops at block boundaries and snapshots cancellation", "[zstd]")
{
  buffer input(64, std::byte{ 42 });
  sink complete;
  auto const encoded = zstd::encode(source{ .input_ = input }, complete);
  REQUIRE(encoded.has_value());
  REQUIRE(complete.calls_ == 4);
  for (unsigned call = 1; call <= complete.calls_; ++call) {
    sink output{ .output_ = {}, .fail_ = call };
    auto const failed = zstd::encode(source{ .input_ = input }, output);
    REQUIRE(failed.error_if()->code_ == errc::io_error);
    REQUIRE(output.calls_ == call);
    REQUIRE(std::ranges::equal(output.output_, bytes(complete.output_).first(output.output_.size())));
  }
  std::stop_source stop;
  auto token = stop.get_token();
  sink output;
  auto write = [&](bytes part) -> dacoexec::write_result {
    auto const accepted = output(part);
    if (output.calls_ == 3) {
      stop.request_stop();
      token = {};
    }
    return accepted;
  };
  auto const cancelled = zstd::encode(source{ .input_ = input }, write, {}, token);
  REQUIRE(cancelled.has_value());
  REQUIRE(cancelled.value_if()->status_ == dacoexec::encode_status::cancelled);
  REQUIRE(cancelled.value_if()->input_bytes_ == 64);
  REQUIRE(cancelled.value_if()->output_bytes_ == output.output_.size());
  REQUIRE(cancelled.value_if()->blocks_ == 1);
  REQUIRE(cancelled.value_if()->frames_ == 0);
  REQUIRE(output.calls_ == 3);
  REQUIRE(std::ranges::equal(output.output_, bytes(complete.output_).first(output.output_.size())));
  auto stalled = [](std::span<std::byte>) -> dacoexec::read_result { return {}; };
  auto const no_progress = zstd::encode(stalled, sink{});
  REQUIRE(no_progress.error_if()->code_ == errc::invalid_argument);
  for (auto size : { 0U, 131073U }) {
    auto const invalid = zstd::encode(source{ .input_ = input }, sink{}, { .block_size_ = size });
    REQUIRE(invalid.error_if()->field_ == field::limits);
  }
}

// NOLINTEND(cppcoreguidelines-avoid-magic-numbers,readability-magic-numbers)
}// namespace
