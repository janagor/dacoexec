#include "cmake/strict/tar_cases.hpp"
#include "support/tar_schedules.hpp"
#include <algorithm>
#include <array>
#include <catch2/catch_test_macros.hpp>
#include <cstddef>
#include <cstdint>
#include <dacoexec/encoder.hpp>
#include <dacoexec/errc.hpp>
#include <dacoexec/gzip.hpp>
#include <dacoexec/result.hpp>
#include <dacoexec/tar.hpp>
#include <dacoexec/tar_decoder.hpp>
#include <limits>
#include <optional>
#include <span>
#include <stop_token>
#include <string>
#include <string_view>
#include <vector>

namespace {
namespace archive = dacoexec::archive;
namespace test = dacoexec::test;
namespace tar = dacoexec::tar;
using dacoexec::errc;
using dacoexec::field;
using dacoexec::read_result;
using dacoexec::write_result;
using bytes = std::span<std::byte const>;
using buffer = std::vector<std::byte>;

// NOLINTBEGIN(cppcoreguidelines-avoid-magic-numbers,readability-magic-numbers) POSIX field offsets and test budgets.
template<class Value> auto checked(std::optional<Value> const &option) -> Value
{
  if (option) { return *option; }
  FAIL("Missing expected value");
}

struct provider
{
  std::optional<tar::file> file_;
  bytes data_;
  std::size_t part_ = 1;
  bool probe_ = false;

  auto next() -> tar::next_file
  {
    auto const item = file_;
    file_.reset();
    return tar::next_file::success(item);
  }

  auto operator()(std::span<std::byte> &page) -> read_result
  {
    auto const count = std::min({ part_, page.size(), data_.size() });
    std::ranges::copy(data_.first(count), page.begin());
    data_ = data_.subspan(count);
    page = {};// A borrowed callback argument may be rebound.
    return { .count_ = count, .final_ = data_.empty() && (!probe_ || count == 0) };
  }
};

struct collector
{
  buffer bytes_;

  auto operator()(bytes part) -> write_result
  {
    bytes_.insert(bytes_.end(), part.begin(), part.end());
    return { .accepted_ = part.size() };
  }
};

auto encode(std::string_view name, bytes input, tar::encode_options options = {}, std::uint64_t modified = 0) -> buffer
{
  provider source{
    .file_ = tar::file{ .name_ = name, .size_ = input.size(), .modified_ = modified }, .data_ = input, .probe_ = true
  };
  collector sink;
  auto const result = tar::encode(source, sink, options);
  REQUIRE(result.has_value());
  REQUIRE(result.value_if()->input_bytes_ == input.size());
  REQUIRE(result.value_if()->output_bytes_ == sink.bytes_.size());
  return sink.bytes_;
}

auto read(bytes input, tar::limits limits = {}) -> std::optional<dacoexec::failure>
{
  tar::decoder parser;
  REQUIRE(parser.reset(limits, 0).has_value());
  std::array<std::byte, 64> page{};
  for (;;) {
    auto const step = parser.step(input, true, page, 1);
    input = input.subspan(parser.progress().consumed_);
    if (auto const *error = step.error_if()) { return *error; }
    if (*step.value_if() == tar::status::done) { return {}; }
  }
}

// Repair the checksum after changing an unrelated field.
void repair(std::span<std::byte> file)
{
  std::ranges::fill(file.subspan(148, 8), std::byte{ ' ' });
  unsigned sum{};
  for (auto const value : file.first(512)) { sum += std::to_integer<unsigned>(value); }
  file.subspan(154).front() = std::byte{};
  for (auto index = 154U; index > 148U;) {
    file.subspan(--index).front() = static_cast<std::byte>('0' + (sum % 8));
    sum /= 8;
  }
}

auto extension(char type, std::string_view body) -> buffer
{
  auto file = encode("metadata", std::as_bytes(std::span(body)));
  file.resize(file.size() - 1024);
  file.at(156) = static_cast<std::byte>(type);
  repair(file);
  return file;
}

void append(buffer &file, bytes more) { file.insert(file.end(), more.begin(), more.end()); }

TEST_CASE("TAR strict smoke", "[tar]")
{
  REQUIRE(test::tar_checks() == 0);
  auto const file = test::tar_fixture();
  tar::decoder reader;
  std::array<std::byte, 3> output{};
  REQUIRE_FALSE(reader.step({}, false, {}, 1).has_value());
  REQUIRE(reader.reset({}, 0).has_value());
  auto const zero = reader.step(file, true, {}, 0);
  REQUIRE(zero.error_if()->field_ == field::work);
  REQUIRE(reader.reset({}, 0).has_value());
  auto const entry = reader.step(file, true, {}, 1);
  REQUIRE(*entry.value_if() == tar::status::entry);
  REQUIRE(reader.progress().consumed_ == 512);
  REQUIRE(reader.progress().reserved_bytes_ == 3);
  REQUIRE(reader.progress().members_ == 1);
  REQUIRE(checked(reader.current().modified_).format_ == archive::timestamp_format::unix_seconds);
  REQUIRE_FALSE(reader.current().verified_);
  auto const pending = bytes(file).subspan(512);
  auto const blocked = reader.step(pending, true, {}, 1);
  REQUIRE(*blocked.value_if() == tar::status::need_output);
  REQUIRE(reader.progress().consumed_ == 0);
  auto const prefix = reader.step(pending, true, std::span(output).first(1), 1);
  REQUIRE(*prefix.value_if() == tar::status::yielded);
  REQUIRE(reader.progress().written_ == 1);
  REQUIRE(reader.progress().decoded_bytes_ == 1);
  REQUIRE(reader.progress().verified_bytes_ == 0);
  REQUIRE_FALSE(reader.step(pending, true, output, 1).has_value());
  REQUIRE(reader.reset().has_value());
  auto const listed = reader.step(file, true, {}, 8);
  REQUIRE(*listed.value_if() == tar::status::entry);
  REQUIRE(reader.step(pending, true, {}, 8).has_value());
  REQUIRE(reader.progress().complete_);
  REQUIRE(reader.progress().delivered_bytes_ == 0);
  REQUIRE_FALSE(reader.cancel().has_value());
}

TEST_CASE("TAR input schedules agree on exact boundaries and diagnostic positions", "[tar]")
{
  auto file = test::tar_fixture();
  for (auto const damage : { 0U, 148U, 515U, 1536U }) {
    if (damage != 0) { file.at(damage) ^= std::byte{ 1 }; }
    auto const expected = test::observe_tar(file, { .split_ = file.size(), .quota_ = 32, .page_ = 128 });
    if (damage != 0) {
      REQUIRE(expected.error_.has_value());
      REQUIRE(checked(expected.error_).has_offset_);
      REQUIRE(checked(expected.error_).bit_offset_ == damage * 8ULL);
      REQUIRE(expected.verified_ == 0);
    } else {
      REQUIRE_FALSE(expected.error_);
      REQUIRE(expected.consumed_ == file.size());
      REQUIRE(expected.verified_ == 3);
    }
    for (std::size_t split = 0; split <= file.size(); ++split) {
      REQUIRE(test::observe_tar(file, { .split_ = split, .quota_ = 1, .page_ = 1 }) == expected);
    }
    if (damage != 0) { file.at(damage) ^= std::byte{ 1 }; }
  }
  for (std::size_t length = 0; length < file.size(); ++length) {
    auto const error = read(bytes(file).first(length));
    REQUIRE(error.has_value());
    REQUIRE(checked(error).code_ == errc::truncated_archive);
    REQUIRE(checked(error).bit_offset_ == length * 8ULL);
  }
}

TEST_CASE("TAR octal fields and unsupported variants are distinguished after header integrity", "[tar]")
{
  // Keep the numeric values and checksum correct, removing only the terminators.
  auto size = test::tar_fixture();
  size.at(134) = std::byte{ '0' };
  size.at(135) = std::byte{ '3' };
  repair(size);
  auto const missing_size_end = checked(read(size));
  REQUIRE(missing_size_end.code_ == errc::invalid_archive);
  REQUIRE(missing_size_end.bit_offset_ == 124 * 8ULL);
  auto sum = test::tar_fixture();
  constexpr std::string_view digits = "00006600";
  std::ranges::copy(std::as_bytes(std::span(digits)), std::span(sum).subspan(148).begin());
  auto const missing_sum_end = checked(read(sum));
  REQUIRE(missing_sum_end.code_ == errc::invalid_archive);
  REQUIRE(missing_sum_end.bit_offset_ == 148 * 8ULL);
  auto spaced = test::tar_fixture();
  spaced.at(135) = std::byte{ ' ' };
  repair(spaced);
  REQUIRE_FALSE(read(spaced));
  for (auto offset : { 100U, 108U, 116U, 124U, 136U, 329U, 337U }) {
    auto file = test::tar_fixture();
    file.at(offset) = std::byte{ '8' };
    repair(file);
    auto const invalid = read(file);
    REQUIRE(invalid.has_value());
    REQUIRE(checked(invalid).code_ == errc::invalid_archive);
    REQUIRE(checked(invalid).bit_offset_ == offset * 8ULL);
  }
  for (char const type : { '1', '2', '3', '4', '6', 'L', 'K', 'S' }) {
    auto file = test::tar_fixture();
    file.at(156) = static_cast<std::byte>(type);
    repair(file);
    auto const error = read(file);
    REQUIRE(error.has_value());
    REQUIRE(checked(error).code_ == errc::unsupported_coder);
  }
  auto file = test::tar_fixture();
  file.at(124) = std::byte{ 128 };
  repair(file);
  auto const binary = read(file);
  REQUIRE(binary.has_value());
  REQUIRE(checked(binary).code_ == errc::unsupported_coder);
  file = test::tar_fixture();
  file.at(156) = std::byte{ '5' };
  repair(file);
  REQUIRE(read(file).has_value());
  file = test::tar_fixture();
  file.at(257) = std::byte{ 'g' };
  repair(file);
  auto const magic = read(file);
  REQUIRE(magic.has_value());
  REQUIRE(checked(magic).field_ == field::signature);
}

TEST_CASE("TAR budgets include unselected data, padding, headers and both end records", "[tar]")
{
  auto const file = test::tar_fixture();
  tar::limits const exact{ .max_input_bytes_ = 2048,
    .max_output_bytes_ = 3,
    .max_archive_bytes_ = 2048,
    .max_entry_bytes_ = 3,
    .max_entries_ = 1,
    .max_metadata_bytes_ = 2045,
    .max_name_bytes_ = 4 };
  REQUIRE_FALSE(read(file, exact));
  for (auto member : { &tar::limits::max_input_bytes_,
         &tar::limits::max_output_bytes_,
         &tar::limits::max_archive_bytes_,
         &tar::limits::max_entry_bytes_,
         &tar::limits::max_entries_,
         &tar::limits::max_metadata_bytes_ }) {
    auto limits = exact;
    --(limits.*member);
    REQUIRE(read(file, limits).has_value());
    limits.*member = 0;
    REQUIRE(read(file, limits).has_value());
  }
  REQUIRE(read(file, { .max_name_bytes_ = 3 }).has_value());
  auto overflow = extension('x', "29 size=18446744073709551615\n");
  append(overflow, file);
  auto const error = read(overflow);
  REQUIRE(error.has_value());
  REQUIRE(checked(error).code_ == errc::numeric_overflow);
}

TEST_CASE("TAR writer uses canonical record sizes and splits long names at slash boundaries", "[tar]")
{
  auto const path = std::string(155, 'a') + "/" + std::string(100, 'b');
  for (auto length : { 0U, 1U, 511U, 512U, 513U }) {
    buffer const data(length, std::byte{ 0xac });
    auto const file = encode(path, data);
    REQUIRE(file.size() == 1536 + (((length + 511) / 512) * 512));
    REQUIRE(std::ranges::equal(bytes(file).subspan(512, length), data));
    REQUIRE(std::ranges::all_of(
      bytes(file).subspan(512 + length), [](std::byte value) -> bool { return value == std::byte{}; }));
    tar::decoder reader;
    REQUIRE(reader.reset({}, 0).has_value());
    auto const entry = reader.step(file, true, {}, 1);
    REQUIRE(*entry.value_if() == tar::status::entry);
    REQUIRE(std::ranges::equal(reader.current().name_, std::as_bytes(std::span(path))));
    REQUIRE(reader.current().size_ == length);
    REQUIRE(test::check_tar_input(file));
  }
  std::string const long_name(4096, 'b');
  auto const file = encode(long_name, {}, { .pax_ = true }, std::numeric_limits<std::uint64_t>::max());
  tar::decoder reader;
  REQUIRE(reader.reset().has_value());
  auto const entry = reader.step(file, true, {}, 64);
  REQUIRE(*entry.value_if() == tar::status::entry);
  REQUIRE(std::ranges::equal(reader.current().name_, std::as_bytes(std::span(long_name))));
  REQUIRE(checked(reader.current().modified_).value_ == std::numeric_limits<std::uint64_t>::max());
  REQUIRE(read(file, { .max_name_bytes_ = 4095 }).has_value());
}

TEST_CASE("TAR pax local overrides expire after one entry and do not change extension sizes", "[tar]")
{
  auto file = extension('g', "15 path=global\n11 mtime=7\n");
  append(file, extension('x', "12 path=old\n14 path=local\n13 mtime=8.5\n9 size=3\n"));
  auto first = test::tar_fixture();
  first.at(134) = std::byte{ '0' };
  repair(first);
  append(file, bytes(first).first(1024));
  append(file, test::tar_fixture());
  tar::decoder reader;
  REQUIRE(reader.reset({ .max_pax_record_bytes_ = 15 }, 0).has_value());
  auto pending = bytes(file);
  std::array<std::byte, 3> data{};
  for (auto const name : { std::string_view("local"), std::string_view("global") }) {
    auto const result = reader.step(pending, true, data, 128);
    REQUIRE(result.has_value());
    REQUIRE(*result.value_if() == tar::status::entry);
    pending = pending.subspan(reader.progress().consumed_);
    REQUIRE(reader.current().size_ == 3);
    REQUIRE(checked(reader.current().modified_).value_ == (name == "local" ? 8U : 7U));
    REQUIRE(std::ranges::equal(reader.current().name_, std::as_bytes(std::span(name))));
  }
  REQUIRE(reader.step(pending, true, data, 128).has_value());
  REQUIRE(reader.progress().complete_);
  REQUIRE(reader.progress().verified_bytes_ == 3);
  REQUIRE(read(file, { .max_pax_record_bytes_ = 14 }).has_value());
  auto const expected = test::observe_tar(file, { .split_ = file.size(), .quota_ = 64, .page_ = 128 });
  for (std::size_t split = 0; split <= file.size(); ++split) {
    REQUIRE(test::observe_tar(file, { .split_ = split, .quota_ = 1, .page_ = 1 }) == expected);
  }
  for (auto const *const malformed : { "8 path=q\n",
         "20 size=2\n",
         "x path=z\n",
         "9 size=8!",
         "10 size=-1\n",
         "14 mtime=2.3.\n",
         "20 GNU.sparse.map=x\n",
         "29 size=18446744073709551616\n" }) {
    auto damaged = extension('x', malformed);
    append(damaged, test::tar_fixture());
    REQUIRE(read(damaged).has_value());
  }
}

TEST_CASE("TAR pax skips opaque extension values and validates interpreted text", "[tar]")
{
  auto binary = extension('x', std::string_view("12 blob=a\0b\n9 size=3\n", 21));
  append(binary, test::tar_fixture());
  REQUIRE_FALSE(read(binary));
  for (auto const bad : { std::string_view("12 bl\0b=abc\n", 12),
         std::string_view("12 path=a\0b\n", 12),
         std::string_view("12 size=1\0002\n", 12),
         std::string_view("13 mtime=1\0002\n", 13) }) {
    auto file = extension('x', bad);
    append(file, test::tar_fixture());
    REQUIRE(checked(read(file)).code_ == errc::invalid_archive);
  }
}

TEST_CASE("TAR known-size providers cannot silently shrink, grow or return zero progress", "[tar]")
{
  auto const input = test::tar_fixture();
  auto const plain = bytes(input).first(3);
  std::string const long_name(101, 'x');
  for (auto compression : { tar::compression::none, tar::compression::gzip, tar::compression::bzip2 }) {
    auto const options = tar::encode_options{ .compression_ = compression };
    for (auto const size : { 0U, 2U, 4U }) {
      provider source{ .file_ = tar::file{ .name_ = "short", .size_ = size }, .data_ = plain };
      collector sink;
      auto const result = tar::encode(source, sink, options);
      REQUIRE_FALSE(result.has_value());
      REQUIRE(result.error_if()->field_ == field::member_size);
    }
    provider empty{ .file_ = tar::file{ .name_ = "bad", .size_ = 3 }, .data_ = plain, .part_ = 0 };
    collector sink;
    REQUIRE_FALSE(tar::encode(empty, sink, options).has_value());
    provider overlong{ .file_ = tar::file{ .name_ = long_name, .size_ = 3 }, .data_ = plain };
    REQUIRE_FALSE(tar::encode(overlong, sink, options).has_value());
  }
  provider very_large{ .file_ = tar::file{ .name_ = "overflow", .size_ = std::numeric_limits<std::uint64_t>::max() },
    .data_ = {} };
  collector sink;
  auto const overflow = tar::encode(very_large, sink, { .pax_ = true });
  REQUIRE(overflow.error_if()->code_ == errc::numeric_overflow);
  REQUIRE(sink.bytes_.empty());
}

TEST_CASE("TAR short writes, cancellation and limit failures are terminal", "[tar]")
{
  auto const file = test::tar_fixture();
  auto const plain = bytes(file).first(3);
  auto const original = provider{ .file_ = tar::file{ .name_ = "f", .size_ = 3 }, .data_ = plain };
  for (auto const limit : { 0U, 511U, 512U, 1023U, 1024U, 2047U }) {
    auto source = original;
    collector sink;
    auto const result = tar::encode(source, sink, { .limits_ = { .max_output_bytes_ = limit } });
    REQUIRE(result.error_if()->code_ == errc::output_limit_exceeded);
    REQUIRE(sink.bytes_.size() <= limit);
  }
  for (auto const policy : { tar::limits{ .max_input_bytes_ = 2 },
         tar::limits{ .max_archive_bytes_ = 2047 },
         tar::limits{ .max_entries_ = 0 },
         tar::limits{ .max_metadata_bytes_ = 2044 } }) {
    auto source = original;
    collector sink;
    REQUIRE_FALSE(tar::encode(source, sink, { .limits_ = policy }).has_value());
  }
  auto source = original;
  std::size_t calls{};
  auto partial = [&](bytes part) -> write_result {
    ++calls;
    return { .accepted_ = part.size() - 1 };
  };
  auto const short_write = tar::encode(source, partial);
  REQUIRE(short_write.error_if()->code_ == errc::io_error);
  REQUIRE(calls == 1);
  REQUIRE(source.data_.size() == 3);
  source = original;
  std::stop_source stop;
  auto cancel = [&](bytes part) -> write_result {
    if (part.size() == 1) { stop.request_stop(); }
    return { .accepted_ = part.size() };
  };
  auto const cancelled = tar::encode(source, cancel, {}, stop.get_token());
  REQUIRE(cancelled.value_if()->status_ == dacoexec::encode_status::cancelled);
  REQUIRE(cancelled.value_if()->input_bytes_ == 1);
  REQUIRE(cancelled.value_if()->output_bytes_ == 513);
}

TEST_CASE("TAR cancellation survives rebinding the caller's stop token", "[tar]")
{
  auto const file = test::tar_fixture();
  auto const plain = bytes(file).subspan(512, 3);
  provider source{ .file_ = tar::file{ .name_ = "file", .size_ = plain.size() }, .data_ = plain };
  std::stop_source stop;
  auto token = stop.get_token();
  collector accepted;
  auto sink = [&](bytes part) -> write_result {
    auto const written = accepted(part);
    stop.request_stop();
    token = {};
    return written;
  };
  auto const result = tar::encode(source, sink, {}, token);
  REQUIRE(result.has_value());
  REQUIRE(result.value_if()->status_ == dacoexec::encode_status::cancelled);
  REQUIRE(result.value_if()->output_bytes_ == 512);
  REQUIRE(result.value_if()->input_bytes_ == 0);
  REQUIRE(source.data_.size() == plain.size());
  auto const complete = encode("file", plain);
  REQUIRE(std::ranges::equal(accepted.bytes_, bytes(complete).first(512)));
}

template<class Decoder> auto exercise_compression(tar::compression compression) -> void
{
  std::vector<std::byte> workspace(Decoder::workspace_size());
  Decoder reader;
  buffer const plain(8193, std::byte{ 'X' });
  auto wire = encode("original", plain, { .compression_ = compression });
  // Stable xorshift32 schedule interleaves narrow input, backpressure and quota changes.
  std::uint32_t seed = 0x9327551U;
  auto next = [&]() -> std::uint32_t {
    seed ^= seed << 13U;
    seed ^= seed >> 17U;
    seed ^= seed << 5U;
    return seed;
  };
  auto const drain = [&](tar::limits policy) -> bool {
    REQUIRE(reader.reset(policy, 0, workspace).has_value());
    std::array<std::byte, 47> page{};
    auto pending = bytes(wire);
    buffer received;
    bool final = false;
    for (;;) {
      auto const provided = final ? pending.size() : std::min<std::size_t>(pending.size(), 1U + (next() % 11U));
      final = provided == pending.size();
      auto const quota = 1U + (next() % 5U);
      auto const step = reader.step(pending.first(provided), final, std::span(page).first(next() % page.size()), quota);
      auto const progress = reader.progress();
      REQUIRE(progress.consumed_ <= provided);
      pending = pending.subspan(progress.consumed_);
      append(received, bytes(page).first(progress.written_));
      if (!step.has_value()) {
        REQUIRE(progress.verified_bytes_ == 0);
        return false;
      }
      if (*step.value_if() == tar::status::done) {
        REQUIRE(received == plain);
        REQUIRE(pending.empty());
        REQUIRE(progress.verified_bytes_ == plain.size());
        return true;
      }
      REQUIRE(progress.verified_bytes_ == 0);
    }
  };
  REQUIRE(reader.reset({}, 0, workspace).has_value());
  REQUIRE(reader.step(wire, true, {}, 1).has_value());
  REQUIRE(reader.cancel().has_value());
  REQUIRE_FALSE(reader.step({}, true, {}, 1).has_value());
  constexpr std::size_t archive_size = 1536 + 8704;
  REQUIRE(
    drain({ .max_input_bytes_ = wire.size(), .max_output_bytes_ = plain.size(), .max_archive_bytes_ = archive_size }));
  REQUIRE_FALSE(drain({ .max_input_bytes_ = wire.size() - 1 }));
  REQUIRE_FALSE(drain({ .max_archive_bytes_ = archive_size - 1 }));
  auto const damage = wire.size() - (compression == tar::compression::gzip ? 8 : 3);
  wire.at(damage) ^= std::byte{ 1 };
  REQUIRE_FALSE(drain({}));
  REQUIRE(reader.progress().delivered_bytes_ == plain.size());
  REQUIRE_FALSE(reader.tar_error());
  wire.at(damage) ^= std::byte{ 1 };
  REQUIRE(drain({}));
}

TEST_CASE("TAR nested readers retain backpressure across pages and require outer integrity", "[tar]")
{
  exercise_compression<tar::gzip_decoder>(tar::compression::gzip);
  exercise_compression<tar::bzip2_decoder>(tar::compression::bzip2);
  std::vector<std::byte> scratch(tar::bzip2_decoder::workspace_size());
  REQUIRE(test::compressed_tar_checks(scratch));
}

TEST_CASE("TAR errors inside gzip retain only the logical TAR location", "[tar]")
{
  auto file = test::tar_fixture();
  file.front() = std::byte{ '!' };
  provider source{ .file_ = {}, .data_ = file };
  collector sink;
  REQUIRE(dacoexec::gzip::encode(source, sink).has_value());
  tar::gzip_decoder reader;
  REQUIRE(reader.reset().has_value());
  auto pending = bytes(sink.bytes_);
  for (;;) {
    auto const status = reader.step(pending, true, {}, 1);
    if (auto const *error = status.error_if()) {
      REQUIRE_FALSE(error->has_offset_);
      REQUIRE((*error).code_ == errc::checksum_mismatch);
      auto const inner = reader.tar_error();
      REQUIRE(inner.has_value());
      REQUIRE(checked(inner).has_offset_);
      REQUIRE(checked(inner).bit_offset_ == 148 * 8ULL);
      break;
    }
    pending = pending.subspan(reader.progress().consumed_);
    REQUIRE_FALSE(reader.progress().complete_);
  }
}

// NOLINTEND(cppcoreguidelines-avoid-magic-numbers,readability-magic-numbers)
}// namespace
