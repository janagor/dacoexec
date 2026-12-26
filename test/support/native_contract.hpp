//! Split, truncation and corruption checks for small independent native archives.
#ifndef DACOEXEC_TEST_NATIVE_CONTRACT_HPP
#define DACOEXEC_TEST_NATIVE_CONTRACT_HPP
#include "../archive_contract.hpp"
#include "archive_cases.hpp"
#include "archive_schedules.hpp"
#include "stream_cases.hpp"
#include <algorithm>
#include <catch2/catch_message.hpp>
#include <catch2/catch_test_macros.hpp>
#include <cstddef>
#include <cstdint>
#include <dacoexec/errc.hpp>
#include <iterator>
#include <span>

namespace dacoexec::test {
struct rejected_archive
{
  errc code_;
  std::size_t consumed_;
  std::size_t decoded_ = 0;
  std::size_t frames_ = 0;
  std::span<std::byte const> prefix_;
};

// Assert the wire contract independently of agreement between schedules.
// Leave room for an erroneous second write and check the untouched suffix.
template<class Decoder>
void check_native_rejection(archive::bytes const &wire, rejected_archive expected, std::size_t cap = schedule_limit)
{
  Decoder decoder;
  auto const scratch = replay_storage(Decoder::workspace_size(schedule_limit));
  constexpr std::byte untouched{ 0xa5 };
  archive::bytes output(expected.decoded_ + 1, untouched);
  auto want = output;
  std::ranges::copy(expected.prefix_, want.begin());
  REQUIRE(decoder.reset({ .max_frame_size_ = schedule_limit, .max_output_bytes_ = cap }, scratch).has_value());
  auto const status = decoder.step(wire, true, output, 4 * schedule_limit);
  REQUIRE(status.error_if());
  CHECK(status.error_if()->code_ == expected.code_);
  auto const progress = decoder.progress();
  CHECK_FALSE(progress.complete_);
  CHECK(progress.consumed_ == expected.consumed_);
  CHECK(progress.input_bytes_ == expected.consumed_);
  CHECK(progress.reserved_bytes_ == expected.decoded_);
  CHECK(progress.decoded_bytes_ == expected.decoded_);
  CHECK(progress.frames_ == expected.frames_);
  CHECK(progress.verified_bytes_ == expected.prefix_.size());
  CHECK(progress.delivered_bytes_ == expected.prefix_.size());
  CHECK(progress.written_ == expected.prefix_.size());
  CHECK(output == want);
}

template<class Decoder, bool alternate> void check_native_headers(archive::known_archives const &known)
{
  constexpr auto first = archive::archive_header;
  constexpr auto body = first + archive::frame_header;
  constexpr std::size_t magic_size = 4;
  constexpr std::size_t plain_size = 1;
  constexpr std::size_t payload_size = 5;
  auto const reject = [](archive::bytes wire, std::size_t offset, std::byte value, rejected_archive expected) -> void {
    CAPTURE(offset, value);
    REQUIRE(wire.at(offset) != value);
    wire.at(offset) = value;
    check_native_rejection<Decoder>(wire, expected);
  };
  rejected_archive const bad_archive{ .code_ = errc::invalid_archive, .consumed_ = first, .prefix_ = {} };
  rejected_archive const bad_frame{ .code_ = errc::invalid_frame, .consumed_ = body, .prefix_ = {} };
  reject(known.raw_, 0, std::byte{}, bad_archive);
  for (auto index = magic_size; index < first; ++index) { reject(known.raw_, index, std::byte{ 1 }, bad_archive); }
  for (auto tag : { alternate ? std::byte{ 3 } : std::byte{ 2 }, std::byte{ 0xfe } }) {
    reject(known.raw_, first, tag, bad_frame);
  }
  for (auto offset : { plain_size, payload_size, archive::crc_offset }) {
    reject(known.empty_, first + offset, std::byte{ 1 }, bad_frame);
  }
  for (auto offset : { plain_size, payload_size }) {
    reject(known.raw_, first + offset, std::byte{}, bad_frame);
    reject(known.raw_, first + offset, std::byte{ 2 }, bad_frame);
    // A one-byte RAW frame with its high size byte set declares 16 MiB + 1.
    auto oversized = known.raw_;
    oversized.resize(body);
    reject(oversized, first + offset + 3, std::byte{ 1 }, bad_frame);
  }
  reject(known.raw_,
    body,
    known.raw_.at(body) ^ std::byte{ 1 },
    { .code_ = errc::checksum_mismatch, .consumed_ = body + 1, .decoded_ = 1, .prefix_ = {} });
}

// Only initialized bytes may influence a decode, including on frame changes.
template<class Decoder>
auto with_dirty_scratch(archive::bytes const &wire, typename Decoder::limits_type limits) -> archive::bytes
{
  constexpr std::byte pattern{ 0xa5 };
  auto const scratch = replay_storage(Decoder::workspace_size(limits.max_frame_size_));
  std::ranges::fill(scratch, pattern);
  archive::bytes plain;
  auto sink = std::back_inserter(plain);
  static_cast<void>(checked_stats(read_archive_with_scratch<Decoder>(wire, sink, limits, scratch)));
  return plain;
}

template<class Decoder> void check_native_publication(archive::known_archives const &known)
{
  // Splice independent frames without re-encoding either one.
  auto const second = known.compressed_.size() - archive::frame_header;
  for (auto const *next : { &known.raw_, &known.compressed_ }) {
    CAPTURE(next->size());
    auto wire = known.compressed_;
    wire.resize(second);
    wire.insert(wire.end(), next->begin() + archive::archive_header, next->end());
    auto plain = known.plain_;
    if (next == &known.raw_) {
      plain.push_back(next->at(archive::archive_header + archive::frame_header));
    } else {
      plain.insert(plain.end(), known.plain_.begin(), known.plain_.end());
    }
    CHECK(
      with_dirty_scratch<Decoder>(wire, { .max_frame_size_ = known.plain_.size(), .max_output_bytes_ = plain.size() })
      == plain);
    check_native_rejection<Decoder>(wire,
      { .code_ = errc::output_limit_exceeded,
        .consumed_ = second + archive::frame_header,
        .decoded_ = known.plain_.size(),
        .frames_ = 1,
        .prefix_ = known.plain_ },
      plain.size() - 1);

    auto damaged = wire;
    damaged.at(second + archive::crc_offset) ^= std::byte{ 1 };
    check_native_rejection<Decoder>(damaged,
      { .code_ = errc::checksum_mismatch,
        .consumed_ = wire.size() - archive::frame_header,
        .decoded_ = plain.size(),
        .frames_ = 1,
        .prefix_ = known.plain_ });
    wire.pop_back();
    check_native_rejection<Decoder>(wire,
      { .code_ = errc::truncated_archive,
        .consumed_ = wire.size(),
        .decoded_ = plain.size(),
        .frames_ = 2,
        .prefix_ = plain });
    for (auto const *broken : { &damaged, &wire }) {
      constexpr std::uint32_t seed = 0x7ca1fa49U;
      for (std::size_t split = 0; split <= broken->size(); ++split) {
        CAPTURE(split);
        REQUIRE(compare_archive_schedules<Decoder>(*broken, seed, split, schedule_limit));
      }
    }
  }
}

template<class Decoder, bool alternate = false> void check_native_contract(archive::known_archives const &known)
{
  constexpr std::uint32_t seed = 0x7ca1fa49U;
  constexpr auto bits = 8U;
  check_native_headers<Decoder, alternate>(known);
  check_native_publication<Decoder>(known);
  auto const limits = typename Decoder::limits_type{ .max_frame_size_ = known.compressed_.size() + known.plain_.size(),
    .max_output_bytes_ = schedule_limit };
  CHECK(
    with_dirty_scratch<Decoder>(known.empty_, { .max_frame_size_ = schedule_limit, .max_output_bytes_ = 0 }).empty());
  CHECK(with_dirty_scratch<Decoder>(known.raw_, limits)
        == archive::bytes{ known.raw_.at(archive::archive_header + archive::frame_header) });
  CHECK(with_dirty_scratch<Decoder>(known.compressed_, limits) == known.plain_);
  for (auto const *source : { &known.empty_, &known.raw_, &known.compressed_ }) {
    auto wire = *source;
    for (std::size_t split = 0; split <= wire.size(); ++split) {
      CAPTURE(split, wire.size());
      REQUIRE(compare_archive_schedules<Decoder>(wire, seed, split, schedule_limit));
      if (split != wire.size()) {
        CHECK(archive_error<Decoder>(std::span(wire).first(split), limits) == errc::truncated_archive);
      }
    }
    for (std::size_t index = 0; index != wire.size(); ++index) {
      for (unsigned bit = 0; bit != bits; ++bit) {
        CAPTURE(index, bit);
        wire.at(index) ^= std::byte{ 1 } << bit;
        REQUIRE(check_archive_input<Decoder>(wire));
        wire.at(index) ^= std::byte{ 1 } << bit;
      }
    }
    wire.push_back(std::byte{});
    CHECK(archive_error<Decoder>(wire, limits) == errc::invalid_archive);
  }
  auto damaged = known.compressed_;
  damaged.at(archive::archive_header + archive::crc_offset) ^= std::byte{ 1 };
  for (std::size_t split = 0; split <= damaged.size(); ++split) {
    REQUIRE(compare_archive_schedules<Decoder>(damaged, seed, split, schedule_limit));
  }
}
}// namespace dacoexec::test
#endif
