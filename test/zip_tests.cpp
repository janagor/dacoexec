#include "cmake/strict/zip_cases.hpp"
#include "support/zip_schedules.hpp"
#include <algorithm>
#include <array>
#include <catch2/catch_test_macros.hpp>
#include <cstddef>
#include <cstdint>
#include <dacoexec/zip.hpp>
#include <limits>
#include <optional>
#include <span>
#include <stop_token>
#include <vector>

namespace {
using namespace dacoexec;
using bytes = std::span<std::byte const>;

struct split_reader
{
  bytes wire_;
  std::uint64_t split_;
  std::uint32_t seed_;
  std::size_t calls_{};

  auto operator()(std::uint64_t offset, std::span<std::byte> page) noexcept -> read_result
  {
    ++calls_;
    seed_ = seed_ * 1664525U + 1013904223U;
    auto length = std::min<std::size_t>(page.size(), 1U + seed_ % 13U);
    if (offset < split_ && length > split_ - offset) { length = split_ - offset; }
    return archive::memory_source{ wire_ }(offset, page.first(length));
  }
};

auto produce(encode_sink auto &sink, zip::method method, zip::encode_options options = {}, std::stop_token stop = {})
  -> result<encode_statistics>
{
  zip::writer<std::remove_reference_t<decltype(sink)>> writer(sink, options, stop);
  auto source = [](std::span<std::byte> page) {
    page.front() = std::byte{ 1 };
    return read_result{ 1, true };
  };
  auto const added = writer.add("x", source, method);
  if (!added.has_value() || added.value_if()->status_ == encode_status::cancelled) {
    CHECK_FALSE(writer.finish().has_value());
    return added;
  }
  return writer.finish();
}
}// namespace

TEST_CASE("ZIP schedules preserve exact boundaries and reject each short prefix", "[zip]")
{
  using namespace dacoexec;
  auto fixture = test::zip_fixture();
  REQUIRE(test::zip_checks() == 0);
  for (std::size_t cut = 0; cut < fixture.size(); ++cut) {
    REQUIRE(test::observe_zip(bytes(fixture).first(cut), 1, 1).error_);
  }
  // Alternate pristine and corrupt first entries and resume the second
  // independently. A one-unit step must never make two source calls.
  zip::index index;
  zip::decoder reader;
  for (std::size_t split = 0; split <= fixture.size(); ++split) {
    for (auto const damaged : { false, true }) {
      if (damaged) { fixture.at(31) ^= std::byte{ 1 }; }
      split_reader source{ fixture, split, 0xCC2B6D31 };
      REQUIRE(index.reset(fixture.size()).has_value());
      for (unsigned i = 0; i < 2; ++i) {
        for (;;) {
          auto const count = source.calls_;
          auto const next = index.step(source, 1);
          REQUIRE(source.calls_ <= count + 1);
          REQUIRE(next.has_value());
          if (*next.value_if() == zip::index_status::entry) { break; }
          REQUIRE(*next.value_if() == zip::index_status::yielded);
        }
        auto const &item = index.current();
        REQUIRE(item.info_.index_ == i);
        REQUIRE(item.local_offset_ == (i == 0 ? 0U : 34U));
        REQUIRE(item.directory_offset_ == 70U);
        REQUIRE(reader.reset(item, { .max_output_bytes_ = 3 }).has_value());
        std::array<std::byte, 3> plain{};
        bool blocked = false;
        for (;;) {
          auto const count = source.calls_;
          auto const offset = reader.progress().delivered_bytes_;
          auto page = std::span(plain).subspan(offset, blocked && offset < 3 ? 1U : 0U);
          auto const result = reader.step(source, page, 1);
          REQUIRE(source.calls_ <= count + 1);
          if (!result.has_value()) {
            REQUIRE(damaged);
            REQUIRE(i == 0);
            REQUIRE(result.error_if()->code_ == errc::checksum_mismatch);
            REQUIRE(result.error_if()->bit_offset_ == 34U * 8U);
            REQUIRE(reader.progress().verified_bytes_ == 0);
            REQUIRE_FALSE(reader.metadata().verified_);
            break;
          }
          if (*result.value_if() == step_status::need_output) { blocked = true; }
          if (*result.value_if() == step_status::done) {
            REQUIRE_FALSE((damaged && i == 0));
            REQUIRE(reader.progress().verified_bytes_ == 3);
            REQUIRE(reader.metadata().verified_);
            REQUIRE(reader.progress().input_bytes_ == *item.info_.compressed_size_);
            REQUIRE(reader.end_offset() == (i == 0 ? 34U : 70U));
            REQUIRE(plain.back() == (i == 0 ? std::byte{ 'c' } : std::byte{ 'z' }));
            break;
          }
        }
        REQUIRE(blocked);
        REQUIRE_FALSE(reader.step(source, {}, 1).has_value());
      }
      REQUIRE(*index.step(source, 1).value_if() == zip::index_status::done);
      if (damaged) { fixture.at(31) ^= std::byte{ 1 }; }
    }
  }
}

TEST_CASE("ZIP range, directory policy, cancellation and reset", "[zip]")
{
  using namespace dacoexec;
  auto const fixture = test::zip_fixture();
  archive::memory_source const source{ fixture };
  zip::index index;
  REQUIRE_FALSE(index.reset(fixture.size(), { .max_input_bytes_ = fixture.size() - 1 }).has_value());
  REQUIRE(index.reset(fixture.size()).has_value());
  REQUIRE(*index.cancel().value_if() == zip::index_status::cancelled);
  REQUIRE_FALSE(index.step(source, 1).has_value());
  REQUIRE(index.reset(fixture.size()).has_value());
  REQUIRE(index.step(source, 0).error_if()->field_ == field::work);
  for (auto read :
    { read_result{}, read_result{ 0, true }, read_result{ 0, false, true }, read_result{ 999, false } }) {
    auto broken = [read](std::uint64_t, std::span<std::byte>) noexcept { return read; };
    REQUIRE(index.reset(fixture.size()).has_value());
    auto const first = index.step(broken, 1);
    REQUIRE_FALSE(first.has_value());
    REQUIRE(first.error_if()->code_
            == (read.failed_  ? errc::io_error
                : read.final_ ? errc::truncated_archive
                              : errc::invalid_argument));
  }
  for (auto policy : { zip::limits{ .max_entries_ = 1 }, zip::limits{ .max_metadata_bytes_ = 115 } }) {
    REQUIRE(index.reset(fixture.size(), policy).has_value());
    REQUIRE(index.step(source, 10).error_if()->code_ == errc::capacity_exceeded);
  }
  REQUIRE(
    index.reset(fixture.size(), { .max_input_bytes_ = fixture.size(), .max_entries_ = 2, .max_metadata_bytes_ = 116 })
      .has_value());
  REQUIRE(*index.step(source, 10).value_if() == zip::index_status::entry);
  zip::decoder reader;
  REQUIRE_FALSE(reader.reset(index.current(), { .max_output_bytes_ = 2 }).has_value());
  REQUIRE(reader.reset(index.current(), { .max_metadata_bytes_ = 30 }).error_if()->code_ == errc::capacity_exceeded);
  REQUIRE(reader.reset(index.current()).has_value());
  REQUIRE(*reader.step(source, {}, 1).value_if() == step_status::yielded);
  REQUIRE(*reader.cancel().value_if() == step_status::cancelled);
  REQUIRE_FALSE(reader.step(source, {}, 1).has_value());
  REQUIRE(reader.reset(index.current()).has_value());
  REQUIRE(reader.step(source, {}, 0).error_if()->field_ == field::work);
  REQUIRE_FALSE(reader.step(source, {}, 1).has_value());

  constexpr auto last = std::numeric_limits<std::uint64_t>::max();
  REQUIRE(detail::support::contains_range(last, last - 2, 2));
  REQUIRE_FALSE(detail::support::contains_range(last, last - 2, 3));
  std::array<std::byte, 2> output{};
  auto high = [](std::uint64_t at, std::span<std::byte> page) noexcept {
    page.front() = std::byte{ 1 };
    return read_result{ 1, at == last - 1 };
  };
  detail::support::range_request request{ last - 2, 2 };
  REQUIRE_FALSE(*request.advance(high, last, output).value_if());
  REQUIRE(*request.advance(high, last, output).value_if());
  REQUIRE_FALSE(detail::support::at_byte(errc::invalid_archive, field::name, last).has_offset_);
}

TEST_CASE("ZIP writer checks exact budgets, partial writes and cancellation", "[zip]")
{
  using namespace dacoexec;
  for (auto method : { zip::method::store, zip::method::deflate }) {
    for (bool wide : { false, true }) {
      std::vector<std::byte> wire;
      std::size_t calls = 0;
      auto sink = [&](bytes part) {
        ++calls;
        wire.insert(wire.end(), part.begin(), part.end());
        return write_result{ part.size() };
      };
      auto const status = produce(sink, method, { .zip64_ = wide });
      REQUIRE(status.has_value());
      REQUIRE(status.value_if()->status_ == encode_status::complete);
      auto const total = wire.size();
      REQUIRE(status.value_if()->output_bytes_ == total);
      REQUIRE_FALSE(test::observe_zip(wire, 1, 1).error_);
      auto const complete = calls;
      for (std::size_t fail = 1; fail <= complete; ++fail) {
        calls = 0;
        auto short_write = [&](bytes part) {
          ++calls;
          return write_result{ part.size() - (calls == fail ? 1U : 0U) };
        };
        auto const broken = produce(short_write, method, { .zip64_ = wide });
        REQUIRE_FALSE(broken.has_value());
        REQUIRE(broken.error_if()->code_ == errc::io_error);
        REQUIRE(calls == fail);
      }
      zip::limits const exact{
        .max_input_bytes_ = 1, .max_output_bytes_ = total, .max_entries_ = 1, .max_metadata_bytes_ = wide ? 173U : 69U
      };
      wire.clear();
      REQUIRE(produce(sink, method, { exact, wide }).has_value());
      REQUIRE(wire.size() == total);
      for (auto which : { field::input, field::output, field::member_count, field::extra }) {
        auto policy = exact;
        if (which == field::input) { --policy.max_input_bytes_; }
        if (which == field::output) { --policy.max_output_bytes_; }
        if (which == field::member_count) { --policy.max_entries_; }
        if (which == field::extra) { --policy.max_metadata_bytes_; }
        auto const failure = produce(sink, method, { policy, wide });
        REQUIRE_FALSE(failure.has_value());
        REQUIRE(failure.error_if()->field_ == which);
      }
      std::stop_source stop;
      calls = 0;
      auto interrupt = [&](bytes part) {
        ++calls;
        stop.request_stop();
        return write_result{ part.size() };
      };
      auto const aborted = produce(interrupt, method, { .zip64_ = wide }, stop.get_token());
      REQUIRE(aborted.has_value());
      REQUIRE(aborted.value_if()->status_ == encode_status::cancelled);
      REQUIRE(calls == 1);
    }
  }
}

TEST_CASE("ZIP selected payload and descriptor stop at the next physical header", "[zip]")
{
  using namespace dacoexec;
  auto const fixture = test::zip_fixture();
  zip::index index;
  zip::decoder reader;
  std::array<std::byte, 4> plain{};
  for (bool reversed : { false, true }) {
    for (bool descriptor : { false, true }) {
      auto wire = fixture;
      if (descriptor) {
        // Claim a descriptor where the next local header already begins.
        wire.at(6) = std::byte{ 8 };
        wire.at(70 + 8) = std::byte{ 8 };
      } else {
        // A self-consistent Store entry whose fourth byte steals the 'P'
        // of the second header. Length and CRC checks alone would pass.
        auto const crc = detail::support::crc32(bytes(wire).subspan(31, 4));
        for (auto offset : { 14U, 70U + 16U }) {
          detail::zip::put32(wire, offset, crc);
          detail::zip::put32(wire, offset + 4, 4);
          detail::zip::put32(wire, offset + 8, 4);
        }
      }
      if (reversed) { std::rotate(wire.begin() + 70, wire.begin() + 117, wire.begin() + 164); }
      archive::memory_source const source{ wire };
      REQUIRE(index.reset(wire.size()).has_value());
      if (reversed) { REQUIRE(*index.step(source, 32).value_if() == zip::index_status::entry); }
      REQUIRE(*index.step(source, 32).value_if() == zip::index_status::entry);
      REQUIRE(reader.reset(index.current()).has_value());
      bool crossed = false;
      auto bounded = [&](std::uint64_t offset, std::span<std::byte> page) noexcept {
        if (offset < 70 && offset + page.size() > 34) { crossed = true; }
        return source(offset, page);
      };
      auto const result = reader.step(bounded, plain, 128);
      REQUIRE_FALSE(crossed);
      REQUIRE_FALSE(result.has_value());
      REQUIRE(result.error_if()->code_ == errc::invalid_archive);
      REQUIRE(reader.progress().delivered_bytes_ == 0);
    }
  }

  auto wire = fixture;
  std::rotate(wire.begin(), wire.begin() + 34, wire.begin() + 70);
  detail::zip::put32(wire, 70 + 42, 36);
  detail::zip::put32(wire, 117 + 42, 0);
  archive::memory_source const source{ wire };
  REQUIRE(index.reset(wire.size()).has_value());
  REQUIRE(*index.step(source, 32).value_if() == zip::index_status::entry);
  REQUIRE(*index.step(source, 32).value_if() == zip::index_status::entry);
  REQUIRE(reader.reset(index.current()).has_value());
  auto bounded = [&](std::uint64_t offset, std::span<std::byte> page) noexcept {
    if (offset < 70 && offset + page.size() > 36) { return read_result{ .failed_ = true }; }
    return source(offset, page);
  };
  auto const status = reader.step(bounded, plain, 512);
  REQUIRE(status.has_value());
  REQUIRE(*status.value_if() == step_status::done);
  REQUIRE(reader.end_offset() == 36);
  REQUIRE(reader.progress().input_bytes_ == 5);
  REQUIRE(plain.at(2) == std::byte{ 'z' });
}

TEST_CASE("ZIP ignores an impossible directory inside the real comment", "[zip]")
{
  using namespace dacoexec;
  auto const fixture = test::zip_fixture();
  for (auto const locator : { false, true }) {
    std::vector<std::byte> wire(fixture.begin(), fixture.end());
    auto const fake = wire.size() + (locator ? 20U : 0U);
    wire.resize(fake + 22);
    detail::zip::put16(wire, 184, locator ? 42 : 22);
    detail::zip::put32(wire, fake, detail::zip::end_signature);
    detail::zip::put16(wire, fake + 8, 1);
    detail::zip::put16(wire, fake + 10, 1);
    detail::zip::put32(wire, fake + 16, 186);
    if (locator) {
      detail::zip::put32(wire, 186, detail::zip::locator_signature);
      detail::zip::put32(wire, 202, 1);
      // Structurally plausible locator, invalid ZIP64 end signature.
      detail::zip::put64(wire, 194, 130);
    }
    auto const seen = test::observe_zip(wire, 1, 1);
    REQUIRE_FALSE(seen.error_);
    REQUIRE(seen.entries_ == 2);
    REQUIRE(seen.bytes_ == 6);
  }
}

TEST_CASE("ZIP end candidates require a structurally valid first central record", "[zip]")
{
  using namespace dacoexec;
  auto const fixture = test::zip_fixture();
  for (auto const bad_extra : { false, true }) {
    std::vector<std::byte> wire(fixture.begin(), fixture.end());
    if (bad_extra) {
      // A plausible central header and name followed by a truncated extra field.
      wire.resize(186 + 48);
      detail::zip::put32(wire, 186, detail::zip::central_signature);
      detail::zip::put16(wire, 186 + 28, 1);
      detail::zip::put16(wire, 186 + 30, 1);
    }
    auto const fake = wire.size();
    wire.resize(fake + 22);
    detail::zip::put16(wire, 184, bad_extra ? 70 : 22);
    detail::zip::put32(wire, fake, detail::zip::end_signature);
    detail::zip::put16(wire, fake + 8, 1);
    detail::zip::put16(wire, fake + 10, 1);
    detail::zip::put32(wire, fake + 12, bad_extra ? 48 : 47);
    detail::zip::put32(wire, fake + 16, bad_extra ? 186 : 139);
    auto const seen = test::observe_zip(wire, 1, 1);
    REQUIRE_FALSE(seen.error_);
    REQUIRE(seen.entries_ == 2);
    REQUIRE(seen.bytes_ == 6);
  }
}

TEST_CASE("ZIP32 accepts 65535 members and rejects the next before writing its header", "[zip]")
{
  using namespace dacoexec;
  std::size_t written = 0;
  auto sink = [&](bytes part) -> write_result {
    written += part.size();
    return { .accepted_ = part.size() };
  };
  auto empty = [](std::span<std::byte>) -> read_result { return { .final_ = true }; };
  zip::writer<decltype(sink)> writer(sink);
  for (unsigned count = 0; count < 65535U; ++count) {
    if (!writer.add("x", empty, zip::method::store).has_value()) {
      FAIL("ZIP32 rejected a representable member count");
    }
  }
  REQUIRE(writer.progress().members_ == 65535U);
  auto const before = written;
  auto const excess = writer.add("x", empty, zip::method::store);
  REQUIRE_FALSE(excess.has_value());
  REQUIRE(excess.error_if()->code_ == errc::numeric_overflow);
  REQUIRE(written == before);
}

TEST_CASE("ZIP selected readers independently limit the whole archive and metadata through EOF", "[zip]")
{
  using namespace dacoexec;
  auto const fixture = test::zip_fixture();
  zip::index index;
  zip::decoder reader;
  for (std::size_t extra : { 0U, 37U }) {
    std::vector<std::byte> wire(fixture.begin(), fixture.end());
    wire.resize(fixture.size() + extra, std::byte{ 'c' });
    detail::zip::put16(wire, 184, static_cast<std::uint16_t>(extra));
    archive::memory_source const source{ wire };
    REQUIRE(index.reset(wire.size()).has_value());
    REQUIRE(*index.step(source, 32).value_if() == zip::index_status::entry);
    auto const &item = index.current();
    REQUIRE(item.directory_end_ == 164);
    REQUIRE(item.archive_size_ == 186 + extra);
    auto const input = reader.reset(item, { .max_input_bytes_ = 185 + extra });
    REQUIRE_FALSE(input.has_value());
    REQUIRE(input.error_if()->code_ == errc::input_limit_exceeded);
    REQUIRE(input.error_if()->field_ == field::input);
    auto const metadata = reader.reset(item, { .max_metadata_bytes_ = 115 + extra });
    REQUIRE_FALSE(metadata.has_value());
    REQUIRE(metadata.error_if()->code_ == errc::capacity_exceeded);
    REQUIRE(metadata.error_if()->field_ == field::extra);
    REQUIRE(reader.reset(item, { .max_input_bytes_ = 186 + extra, .max_metadata_bytes_ = 116 + extra }).has_value());
    std::array<std::byte, 3> plain{};
    auto const status = reader.step(source, plain, 64);
    REQUIRE(status.has_value());
    REQUIRE(*status.value_if() == step_status::done);
    REQUIRE(reader.progress().verified_bytes_ == 3);
  }
}
