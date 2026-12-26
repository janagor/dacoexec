#include "cmake/strict/seven_zip_cases.hpp"
#include "support/seven_zip_schedules.hpp"
#include <algorithm>
#include <array>
#include <catch2/catch_test_macros.hpp>
#include <cstddef>
#include <cstdint>
#include <dacoexec/archive.hpp>
#include <dacoexec/decoder.hpp>
#include <dacoexec/detail/support/crc32.hpp>
#include <dacoexec/detail/support/endian.hpp>
#include <dacoexec/encoder.hpp>
#include <dacoexec/errc.hpp>
#include <dacoexec/result.hpp>
#include <dacoexec/seven_zip.hpp>
#include <dacoexec/xz_decoder.hpp>
#include <limits>
#include <span>
#include <stop_token>
#include <string_view>
#include <vector>

namespace {
namespace archive = dacoexec::seven_zip;
namespace test = dacoexec::test;
using dacoexec::archive::memory_source;
using dacoexec::archive::kind;
using dacoexec::detail::support::crc32;
using dacoexec::detail::support::write_le;
using dacoexec::field;
using dacoexec::errc;
using dacoexec::step_status;
using dacoexec::write_result;
using bytes = std::span<std::byte const>;
using buffer = std::vector<std::byte>;

// NOLINTBEGIN(cppcoreguidelines-avoid-magic-numbers,readability-magic-numbers) 7z wire positions and fixture limits.
struct collector
{
  buffer wire_;

  auto operator()(bytes part) -> write_result
  {
    wire_.insert(wire_.end(), part.begin(), part.end());
    return { .accepted_ = part.size() };
  }
};

auto checked(bytes wire) -> test::seven_zip_observation
{
  auto const seen = test::observe_seven_zip(wire, { .split_ = wire.size() / 2, .quota_ = 1 });
  REQUIRE(seen == test::observe_seven_zip(wire, { .split_ = wire.size(), .quota_ = 128 }));
  return seen;
}

void seal(std::span<std::byte> wire, std::size_t offset)
{
  auto const header = bytes(wire).subspan(offset);
  std::ranges::copy(write_le<std::uint64_t>(offset - 32), wire.subspan(12).begin());
  std::ranges::copy(write_le<std::uint64_t>(header.size()), wire.subspan(20).begin());
  std::ranges::copy(write_le(crc32(header)), wire.subspan(28).begin());
  std::ranges::copy(write_le(crc32(bytes(wire).subspan(12, 20))), wire.subspan(8).begin());
}

auto solid() -> buffer
{
  auto const raw = test::seven_zip_fixture();
  auto const prefix = bytes(raw).first(59);
  buffer wire(prefix.begin(), prefix.end());
  // One Copy folder with two files, "a" and "bc". The second size is implicit.
  constexpr std::array<unsigned char, 32> tail{ 8,
    13,
    2,
    9,
    1,
    10,
    1,
    0x43,
    0xbe,
    0xb7,
    0xe8,
    0x38,
    0x2b,
    0xa9,
    0xc2,
    0,
    0,
    5,
    2,
    17,
    9,
    0,
    'a',
    0,
    0,
    0,
    'b',
    0,
    0,
    0,
    0,
    0 };
  auto const suffix = std::as_bytes(std::span(tail));
  wire.insert(wire.end(), suffix.begin(), suffix.end());
  seal(wire, 35);
  return wire;
}

constexpr archive::limits small{ .max_header_bytes_ = 128,
  .max_expanded_header_bytes_ = 0,
  .max_dictionary_bytes_ = 0 };

struct directory
{
  archive::index index_;
  std::array<std::byte, archive::index::workspace_size(small)> memory_{};

  auto begin(bytes wire, archive::limits limits = small) -> bool
  {
    memory_source const source{ wire };
    if (!index_.reset(wire.size(), limits, memory_).has_value()) { return false; }
    auto const first = index_.step(source, 512);
    return first.has_value() && *first.value_if() == archive::index_status::entry;
  }
};
}// namespace

TEST_CASE("7z one-file wire vector covers every split and short truncation", "[seven_zip]")
{
  REQUIRE(test::seven_zip_checks() == 0);
  auto wire = test::seven_zip_fixture();
  for (std::size_t cut = 0; cut < wire.size(); ++cut) { REQUIRE(checked(bytes(wire).first(cut)).error_); }
  std::uint32_t seed = 0x456754fe;
  for (bool const damaged : { false, true }) {
    if (damaged) { wire.at(65) ^= std::byte{ 1 }; }
    auto const seen = checked(wire);
    if (damaged) {
      REQUIRE(seen.error_ == dacoexec::failure(errc::checksum_mismatch, field::header_checksum, 224));
      REQUIRE(seen.entries_ == 0);
    } else {
      REQUIRE(!seen.error_);
      REQUIRE(seen.hash_ == crc32(bytes(wire).subspan(32, 3)));
      REQUIRE(seen.verified_ == 3);
    }
    for (std::size_t split = 0; split <= wire.size(); ++split) {
      seed = (seed * 1664525U) + 1013904223U;
      REQUIRE(test::observe_seven_zip(wire, { .split_ = split, .quota_ = 1 + (seed % 17) }) == seen);
    }
  }
  wire = test::seven_zip_fixture();
  wire.at(12) ^= std::byte{ 1 };
  REQUIRE(checked(wire).error_ == dacoexec::failure(errc::checksum_mismatch, field::header_checksum, 64));
  std::ranges::fill(std::span(wire).subspan(12, 8), std::byte{ 0xff });
  std::ranges::copy(write_le(crc32(bytes(wire).subspan(12, 20))), std::span(wire).subspan(8).begin());
  REQUIRE(checked(wire).error_ == dacoexec::failure(errc::truncated_archive, field::input, 96));
}

TEST_CASE("7z validates graph edges, unsupported methods and file properties before listing", "[seven_zip]")
{
  auto const rejected = [](unsigned offset, unsigned value, errc code) -> void {
    auto wire = test::seven_zip_fixture();
    wire.at(offset) = static_cast<std::byte>(value);
    seal(wire, 35);
    auto const seen = checked(wire);
    REQUIRE(seen.entries_ == 0);
    if (!seen.error_) { FAIL("Malformed 7z header accepted"); }
    REQUIRE(seen.error_->code_ == code);
  };
  rejected(41, 4, errc::invalid_archive);// Packed stream overlaps the next header
  rejected(45, 2, errc::invalid_archive);// Inconsistent folder count
  rejected(46, 1, errc::unsupported_coder);// External folder records
  rejected(49, 4, errc::unsupported_coder);// Unsupported x86 BCJ
  rejected(51, 4, errc::invalid_archive);// Copy changes length
  rejected(61, 2, errc::invalid_archive);// Missing stream
  rejected(64, 1, errc::unsupported_coder);// External names
  rejected(66, 0xdc, errc::invalid_archive);// Unpaired low surrogate
  auto invalid_name = solid();
  invalid_name.at(86) = std::byte{ 0xdc };// Second name fails after the first validated
  seal(invalid_name, 35);
  directory listing;
  REQUIRE(!listing.begin(invalid_name));
  REQUIRE(listing.index_.progress() == 0);
  auto const raw = test::seven_zip_fixture();
  auto const base = bytes(raw).first(47);
  for (unsigned const target : { 0U, 1U, 3U }) {
    // Three coders. The first bind is 0 -> 1. The next is a cycle,
    // a duplicate input, or an out-of-range input respectively.
    std::array<unsigned char, 19> const graph{
      3, 1, 0, 0x21, 3, 1, 0, 4, 3, 3, 5, 1, 1, 0, static_cast<unsigned char>(target), 1, 12, 3, 3
    };
    auto const encoded = std::as_bytes(std::span(graph));
    buffer wire(base.begin(), base.end());
    wire.insert(wire.end(), encoded.begin(), encoded.end());
    auto const rest = bytes(raw).subspan(51);
    wire.insert(wire.end(), rest.begin(), rest.end());
    seal(wire, 35);
    REQUIRE(checked(wire).error_);
  }
}

TEST_CASE("7z solid selection replays siblings and validates all file and folder CRCs", "[seven_zip]")
{
  auto wire = solid();
  auto const seen = checked(wire);
  REQUIRE(!seen.error_);
  REQUIRE(seen.entries_ == 2);
  REQUIRE(seen.bytes_ == 3);
  REQUIRE(seen.verified_ == 3);
  directory listing;
  archive::decoder stream;
  memory_source const source{ wire };
  std::array<std::byte, 1> output{};
  auto policy = small;
  policy.max_output_bytes_ = 1;
  for (unsigned const offset : { 0U, 54U, 70U }) {
    if (offset != 0) {
      wire.at(offset) ^= std::byte{ 1 };
      seal(wire, 35);
    }
    REQUIRE(listing.begin(wire, policy));
    auto const &item = listing.index_.current();
    REQUIRE(item.solid());
    REQUIRE(!item.info().compressed_size_);
    REQUIRE(item.folder_bytes() == 3);
    REQUIRE(stream.reset(item, policy, {}).has_value());
    auto const blocked = stream.step(source, {}, 64);
    REQUIRE(blocked.has_value());
    REQUIRE(*blocked.value_if() == step_status::need_output);
    REQUIRE(stream.progress().decoded_bytes_ == 1);
    REQUIRE(stream.progress().delivered_bytes_ == 0);
    REQUIRE(stream.progress().verified_bytes_ == 0);
    auto const result = stream.step(source, output, 64);
    REQUIRE(output.front() == std::byte{ 'a' });
    REQUIRE(stream.replayed_bytes() == 3);
    REQUIRE(stream.progress().input_bytes_ == 3);
    REQUIRE(stream.progress().delivered_bytes_ == 1);
    REQUIRE(stream.metadata().verified_ == (offset == 0));
    if (offset != 0) {
      REQUIRE(result.error_if() != nullptr);
      REQUIRE(result.error_if()->code_ == errc::checksum_mismatch);
      wire.at(offset) ^= std::byte{ 1 };
      seal(wire, 35);
    } else {
      REQUIRE(result.has_value());
      REQUIRE(*result.value_if() == step_status::done);
    }
  }
  wire.at(63) = std::byte{ 4 };
  seal(wire, 35);
  REQUIRE(checked(wire).error_);
}

TEST_CASE("7z applies independent header, stream, workspace and publication limits", "[seven_zip]")
{
  auto const wire = test::seven_zip_fixture();
  memory_source const source{ wire };
  directory listing;
  archive::decoder stream;
  constexpr archive::limits exact{ .max_input_bytes_ = 71,
    .max_output_bytes_ = 3,
    .max_folder_bytes_ = 3,
    .max_total_bytes_ = 3,
    .max_header_bytes_ = 36,
    .max_expanded_header_bytes_ = 0,
    .max_dictionary_bytes_ = 0,
    .max_entries_ = 1,
    .max_folders_ = 1,
    .max_name_bytes_ = 1,
    .max_coders_ = 1 };
  REQUIRE(listing.begin(wire, exact));
  REQUIRE(stream.reset(listing.index_.current(), exact, {}).has_value());
  auto less = exact;
  --less.max_output_bytes_;
  REQUIRE(!stream.reset(listing.index_.current(), less, {}).has_value());
  auto const check = [&](archive::limits policy) -> void {
    REQUIRE(listing.begin(wire, exact));
    REQUIRE(!stream.reset(listing.index_.current(), policy, {}).has_value());
    REQUIRE(!listing.begin(wire, policy));
  };
  less = exact;
  --less.max_input_bytes_;
  check(less);
  less = exact;
  --less.max_folder_bytes_;
  check(less);
  less = exact;
  --less.max_total_bytes_;
  check(less);
  less = exact;
  --less.max_header_bytes_;
  check(less);
  less = exact;
  --less.max_entries_;
  check(less);
  less = exact;
  --less.max_folders_;
  check(less);
  less = exact;
  --less.max_name_bytes_;
  check(less);
  less = exact;
  --less.max_coders_;
  check(less);
  REQUIRE(!listing.begin(wire, { .max_expanded_header_bytes_ = std::numeric_limits<std::size_t>::max() }));
  REQUIRE(listing.begin(wire));
  REQUIRE(listing.index_.cancel().has_value());
  REQUIRE(!listing.index_.step(source, 1).has_value());
  REQUIRE(listing.begin(wire));
  REQUIRE(!listing.index_.step(source, 0).has_value());
  auto const broken = [](std::uint64_t, std::span<std::byte>) noexcept -> dacoexec::read_result {
    return { .failed_ = true };
  };
  REQUIRE(listing.index_.reset(wire.size(), small, listing.memory_).has_value());
  auto const failed = listing.index_.step(broken, 1);
  REQUIRE(failed.error_if() != nullptr);
  REQUIRE(failed.error_if()->code_ == errc::io_error);
  REQUIRE(listing.begin(wire));
  REQUIRE(stream.reset(listing.index_.current(), small, {}).has_value());
  REQUIRE(!stream.step(broken, {}, 1).has_value());
}

TEST_CASE("7z encoded Copy header has independent packed and expanded budgets", "[seven_zip]")
{
  auto const raw = test::seven_zip_fixture();
  buffer wire(raw.begin(), raw.end());
  // The packed directory is the original 36-byte plain directory after 'abc'.
  constexpr std::array<unsigned char, 18> descriptor{ 23, 6, 3, 1, 9, 36, 0, 7, 11, 1, 0, 1, 1, 0, 12, 36, 0, 0 };
  auto const data = std::as_bytes(std::span(descriptor));
  wire.insert(wire.end(), data.begin(), data.end());
  seal(wire, raw.size());
  REQUIRE(!checked(wire).error_);
  directory listing;
  auto policy = small;
  policy.max_header_bytes_ = 54;
  policy.max_expanded_header_bytes_ = 36;
  REQUIRE(listing.begin(wire, policy));
  --policy.max_expanded_header_bytes_;
  REQUIRE(!listing.begin(wire, policy));
  ++policy.max_expanded_header_bytes_;
  --policy.max_header_bytes_;
  REQUIRE(!listing.begin(wire, policy));
}

TEST_CASE("7z writes independent Copy, LZMA and LZMA2 folders with checked UTF-8 and filters", "[seven_zip]")
{
  buffer input(16387);
  for (std::size_t index = 0; index < input.size(); ++index) { input.at(index) = static_cast<std::byte>(index * 37); }
  constexpr std::string_view name = "test-\xf0\x9f\x8c\x8d";
  for (auto method : { archive::method::copy, archive::method::lzma, archive::method::lzma2 }) {
    std::array const entries{ archive::file{ .name_ = "folder", .data_ = {}, .kind_ = kind::directory },
      archive::file{ .name_ = name, .data_ = {} },
      archive::file{ .name_ = name, .data_ = input, .method_ = method, .modified_ = 100 } };
    archive::encode_options options{ .limits_ = test::seven_zip_limits,
      .properties_ = { .dictionary_size_ = 4096 },
      .filters_ = { .branch_ = dacoexec::xz::bcj::powerpc, .delta_distance_ = 3 } };
    collector sink;
    auto const encoded = archive::encode(entries, sink, options);
    REQUIRE(encoded.has_value());
    REQUIRE(encoded.value_if()->output_bytes_ == sink.wire_.size());
    REQUIRE(encoded.value_if()->input_bytes_ == input.size());
    REQUIRE(encoded.value_if()->members_ == entries.size());
    REQUIRE(encoded.value_if()->blocks_ == 1);
    auto const seen = checked(sink.wire_);
    REQUIRE(!seen.error_);
    REQUIRE(seen.hash_ == crc32(input));
    REQUIRE(seen.verified_ == input.size());
    REQUIRE(seen.directories_ == 1);
    auto const names = std::as_bytes(std::span(name));
    auto const hash =
      dacoexec::detail::support::extend_crc32(crc32(std::as_bytes(std::span(std::string_view("folder")))), names);
    REQUIRE(seen.names_ == dacoexec::detail::support::extend_crc32(hash, names));
    collector second;
    options.limits_.max_output_bytes_ = sink.wire_.size();
    REQUIRE(archive::encode(entries, second, options).has_value());
    REQUIRE(second.wire_ == sink.wire_);
    --options.limits_.max_output_bytes_;
    second.wire_.clear();
    REQUIRE(!archive::encode(entries, second, options).has_value());
    REQUIRE(second.wire_.empty());
  }
}

TEST_CASE("7z preserves FILETIME and sizes the selected compressed folder independently", "[seven_zip]")
{
  auto const input = test::seven_zip_fixture();
  constexpr std::uint64_t stamp = 0xfeeddada01234567ULL;
  for (auto method : { archive::method::lzma, archive::method::lzma2 }) {
    std::array const files{ archive::file{ .name_ = "a", .data_ = input, .method_ = method, .modified_ = stamp } };
    archive::encode_options const options{ .limits_ = test::seven_zip_limits,
      .properties_ = { .dictionary_size_ = 4096 } };
    collector sink;
    REQUIRE(archive::encode(files, sink, options).has_value());
    archive::index index;
    auto policy = small;
    policy.max_dictionary_bytes_ = 4096;
    buffer scratch(archive::index::workspace_size(policy));
    memory_source const source{ sink.wire_ };
    REQUIRE(index.reset(sink.wire_.size(), policy, scratch).has_value());
    auto const result = index.step(source, 512);
    REQUIRE(result.has_value());
    REQUIRE(*result.value_if() == archive::index_status::entry);
    auto const &item = index.current();
    auto const modified = item.info().modified_;
    if (!modified) { FAIL("Missing modification timestamp"); }
    REQUIRE(modified->format_ == dacoexec::archive::timestamp_format::filetime);
    REQUIRE(modified->value_ == stamp);
    buffer memory(item.workspace_size(), std::byte{ 0x9a });
    REQUIRE(!memory.empty());
    archive::decoder stream;
    REQUIRE(!stream.reset(item, policy, std::span(memory).subspan(1)).has_value());
    --policy.max_dictionary_bytes_;
    REQUIRE(!stream.reset(item, policy, memory).has_value());
    ++policy.max_dictionary_bytes_;
    REQUIRE(stream.reset(item, policy, memory).has_value());
  }
}

TEST_CASE("7z writer snapshots options, checks short writes and preserves cancellation prefixes", "[seven_zip]")
{
  auto const data = test::seven_zip_fixture();
  std::array files{ archive::file{ .name_ = "name", .data_ = data } };
  collector sink;
  auto const fail = [](bytes part) -> write_result { return { .accepted_ = part.size() - 1 }; };
  REQUIRE(!archive::encode(files, fail).has_value());
  std::stop_source stop;
  auto token = stop.get_token();
  auto const interrupt = [&](bytes part) -> write_result {
    static_cast<void>(stop.request_stop());
    token = {};
    return sink(part);
  };
  auto const cancelled = archive::encode(files, interrupt, {}, token);
  REQUIRE(cancelled.has_value());
  REQUIRE(cancelled.value_if()->status_ == dacoexec::encode_status::cancelled);
  REQUIRE(cancelled.value_if()->output_bytes_ == 32);
  REQUIRE(sink.wire_.size() == 32);
  sink.wire_.clear();
  REQUIRE(!archive::encode(files, sink, { .limits_ = { .max_input_bytes_ = 70 } }).has_value());
  REQUIRE(sink.wire_.empty());
  files.front().name_ = "\xc0\x80";
  REQUIRE(!archive::encode(files, sink).has_value());
  files.front().name_ = "good";
  auto const rebind = [&](bytes part) -> write_result {
    files.front() = { .name_ = "changed", .data_ = {} };
    return sink(part);
  };
  REQUIRE(archive::encode(files, rebind).has_value());
  REQUIRE(checked(sink.wire_).verified_ == data.size());
}

TEST_CASE("7z cancellation accounts for accepted partial and complete folders", "[seven_zip]")
{
  buffer data(4100);
  std::array const files{ archive::file{ .name_ = "two pages", .data_ = data } };
  for (auto const count : { 4096U, 4100U }) {
    collector sink;
    std::stop_source stop;
    auto const interrupt = [&](bytes part) -> write_result {
      auto const result = sink(part);
      if (sink.wire_.size() == 32 + count) { static_cast<void>(stop.request_stop()); }
      return result;
    };
    auto const cancelled = archive::encode(files, interrupt, {}, stop.get_token());
    REQUIRE(cancelled.has_value());
    REQUIRE(cancelled.value_if()->status_ == dacoexec::encode_status::cancelled);
    REQUIRE(cancelled.value_if()->output_bytes_ == sink.wire_.size());
    REQUIRE(cancelled.value_if()->input_bytes_ == count);
    REQUIRE(cancelled.value_if()->blocks_ == (count == data.size() ? 1U : 0U));
  }
}

// NOLINTEND(cppcoreguidelines-avoid-magic-numbers,readability-magic-numbers)
