#include "../src/encoder_driver.hpp"
#include "support/host_io.hpp"
#include <algorithm>
#include <array>
#include <catch2/catch_message.hpp>
#include <catch2/catch_test_macros.hpp>
#include <cstddef>
#include <cstdint>
#include <dacoexec/ans.hpp>
#include <dacoexec/arithmetic.hpp>
#include <dacoexec/decoder.hpp>
#include <dacoexec/deflate.hpp>
#include <dacoexec/deflate_decoder.hpp>
#include <dacoexec/detail/codec/encode_io.hpp>
#include <dacoexec/detail/codec/frame_header.hpp>
#include <dacoexec/detail/codec/native_fields.hpp>
#include <dacoexec/detail/deflate/bits.hpp>
#include <dacoexec/detail/deflate/dynamic.hpp>
#include <dacoexec/detail/deflate/encode.hpp>
#include <dacoexec/detail/deflate/input_bits.hpp>
#include <dacoexec/detail/lz77/matcher.hpp>
#include <dacoexec/detail/rle/encode.hpp>
#include <dacoexec/encoder.hpp>
#include <dacoexec/errc.hpp>
#include <dacoexec/gzip.hpp>
#include <dacoexec/result.hpp>
#include <dacoexec/rle.hpp>
#include <dacoexec/rle_decoder.hpp>
#include <dacoexec/trace.hpp>
#include <dacoexec/zlib.hpp>
#include <limits>
#include <span>
#include <stop_token>
#include <vector>

namespace {
using dacoexec::errc;
using dacoexec::field;
using dacoexec::failure;
using dacoexec::result;
using dacoexec::encode_status;
using dacoexec::read_result;
using dacoexec::write_result;
namespace codec = dacoexec::detail::codec;

struct options
{
  std::size_t block_size_ = 2;
  std::uint64_t max_input_bytes_ = 4;
  std::uint64_t max_output_bytes_ = 4;
};

template<class Output> struct copy_encoder
{
  Output output_;

  static auto start() -> result<void> { return result<void>::success(); }

  auto write(std::span<std::byte const> input, bool /*final*/) -> result<void> { return output_.write(input); }

  static auto finish(dacoexec::encode_statistics & /*stats*/) -> result<void> { return result<void>::success(); }
};

auto copy_blocks(auto &source, auto &sink, options limits = {}, std::stop_token const &stop = {})
  -> codec::encode_result
{
  return codec::encode_stream(source, sink, limits, stop, { .maximum_ = 4 }, [](auto output) -> auto {
    return copy_encoder{ .output_ = output };
  });
}
}// namespace

TEST_CASE("Native encoding stops on the first host failure or invalid read", "[encoder]")
{
  using dacoexec::test::page_source;
  using dacoexec::test::bounded_sink;
  constexpr std::array input{ std::byte{ 1 }, std::byte{ 2 }, std::byte{ 3 }, std::byte{ 4 } };
  std::array<std::byte, 4> output{};
  page_source failed{ .remaining_ = std::span(input).first(2), .fail_ = true };
  bounded_sink full{ .storage_ = output };
  CHECK(*copy_blocks(failed, full).error_if() == failure{ errc::io_error, field::input });
  CHECK(failed.calls_ == 2);
  CHECK(full.accepted_ == 2);
  for (auto size : { 0U, 1U }) {
    page_source source{ .remaining_ = input };
    bounded_sink short_sink{ .storage_ = std::span(output).first(size) };
    CHECK(*copy_blocks(source, short_sink).error_if() == failure{ errc::io_error, field::output });
    CHECK(source.calls_ == 1);
    CHECK(short_sink.calls_ == 1);
    CHECK(short_sink.accepted_ == size);
    CHECK(std::ranges::equal(std::span(output).first(size), std::span(input).first(size)));
  }
  for (auto count : { 0U, 3U }) {
    auto invalid = [count](auto /*page*/) -> read_result { return read_result{ .count_ = count }; };
    CHECK(*copy_blocks(invalid, full).error_if() == failure{ errc::invalid_argument, field::input });
  }
}

TEST_CASE("Native callbacks cannot change the offered count by rebinding spans", "[encoder]")
{
  namespace rle = dacoexec::rle;
  constexpr rle::encode_options limits{ .block_size_ = 1 };
  dacoexec::test::page_source empty{};
  auto short_write = [](std::span<std::byte const> &page) -> write_result {
    page = {};
    return {};
  };
  auto const rejected = rle::encode(empty, short_write, limits);
  REQUIRE(rejected.error_if());
  CHECK(*rejected.error_if() == failure{ errc::io_error, field::output });
  CHECK(empty.calls_ == 0);

  std::array<std::byte, 2> extra{};
  auto overread = [&](std::span<std::byte> &page) -> read_result {
    page = extra;
    return { .count_ = page.size(), .final_ = true };
  };
  auto consume = [](std::span<std::byte const> &page) -> write_result {
    auto const size = page.size();
    page = {};
    return { .accepted_ = size };
  };
  auto const invalid = rle::encode(overread, consume, limits);
  REQUIRE(invalid.error_if());
  CHECK(*invalid.error_if() == failure{ errc::invalid_argument, field::input });

  auto supply = [](std::span<std::byte> &page) -> read_result {
    page.front() = std::byte{ 'A' };
    page = {};
    return { .count_ = 1, .final_ = true };
  };
  auto const complete = rle::encode(supply, consume, limits);
  REQUIRE(complete.value_if());
  CHECK(complete.value_if()->status_ == encode_status::complete);
  CHECK(complete.value_if()->input_bytes_ == 1);
  CHECK(complete.value_if()->output_bytes_ == codec::native_archive_size + (2 * codec::frame_header_size) + 1);
}

TEST_CASE("A native stop request cancels between blocks without claiming completion", "[encoder]")
{
  std::stop_source stop;
  std::array<std::byte, 4> input{};
  dacoexec::client::encode_reader source(input);
  auto sink = [&](auto bytes) -> write_result {
    CHECK(stop.request_stop());
    return write_result{ .accepted_ = bytes.size() };
  };
  auto const cancelled = copy_blocks(source, sink, {}, stop.get_token());
  REQUIRE(cancelled.value_if());
  CHECK(cancelled.value_if()->status_ == encode_status::cancelled);
  CHECK(cancelled.value_if()->input_bytes_ == 2);
  CHECK(cancelled.value_if()->output_bytes_ == 2);
  CHECK(cancelled.value_if()->frames_ == 1);
  CHECK_FALSE(dacoexec::client::require_complete(cancelled).has_value());
  auto const early = copy_blocks(source, sink, {}, stop.get_token());
  REQUIRE(early.value_if());
  CHECK(early.value_if()->status_ == encode_status::cancelled);
  CHECK(early.value_if()->input_bytes_ == 0);
}

TEST_CASE("Native I/O checks full writes, overreports and cumulative overflow", "[encoder]")
{
  std::array<std::byte, 2> bytes{};
  auto sink = [](auto data) -> write_result { return write_result{ .accepted_ = data.size(), .failed_ = true }; };
  std::uint64_t total = 0;
  constexpr auto maximum = std::numeric_limits<std::uint64_t>::max();
  codec::encode_output writer{ sink, maximum, total };
  CHECK(*writer.write(bytes).error_if() == failure{ errc::io_error, field::output });
  CHECK(total == bytes.size());
  total = maximum - 1;
  CHECK(*writer.write(bytes).error_if() == failure{ errc::numeric_overflow, field::output });
  CHECK(total == maximum - 1);
  auto invalid = [](auto data) -> write_result { return write_result{ .accepted_ = data.size() + 1 }; };
  total = 0;
  codec::encode_output broken{ invalid, maximum, total };
  CHECK(*broken.write(bytes).error_if() == failure{ errc::invalid_argument, field::output });
  CHECK(total == 0);
}

TEST_CASE("DRL1 encoding reserves the wire budget and checks every frame with the strict decoder", "[encoder]")
{
  using dacoexec::test::page_source;
  using dacoexec::test::bounded_sink;
  constexpr std::byte value{ 'A' };
  constexpr std::size_t longest = 130;
  std::array<std::byte, longest> scratch{};
  std::array<std::byte, longest> plain{};
  std::array<std::byte, longest> wire{};
  using bytes = std::vector<std::byte>;
  for (auto const &data :
    std::vector<bytes>{ {}, bytes(3, value), bytes(longest, value), { value, value, value, std::byte{ 'B' } } }) {
    CAPTURE(data.size());
    auto const nonempty = data.size() == 4 ? 4U : 2U;
    auto const body = data.empty() ? 0U : nonempty;
    auto const expected = codec::native_archive_size + ((data.empty() ? 1U : 2U) * codec::frame_header_size) + body;
    auto encode = [&](options limits) -> codec::encode_result {
      page_source source{ .remaining_ = data };
      bounded_sink sink{ .storage_ = wire };
      auto const status = dacoexec::detail::rle::encode(source, sink, limits, {});
      CHECK(sink.accepted_ <= limits.max_output_bytes_);
      return status;
    };
    options limits{ .block_size_ = longest, .max_input_bytes_ = data.size(), .max_output_bytes_ = expected };
    auto const encoded = encode(limits);
    REQUIRE(encoded.value_if());
    CHECK(encoded.value_if()->status_ == encode_status::complete);
    CHECK(encoded.value_if()->output_bytes_ == expected);
    CHECK(encoded.value_if()->input_bytes_ == data.size());
    if (!data.empty()) {
      CHECK(wire.at(codec::native_archive_size) == (data.size() == 4 ? std::byte{ 0 } : std::byte{ 1 }));
    }
    dacoexec::rle::decoder decoder;
    REQUIRE(decoder.reset({ longest, data.size() }, scratch).has_value());
    auto const status = decoder.step(std::span(wire).first(expected), true, plain, 64);
    REQUIRE(status.value_if());
    CHECK(*status.value_if() == dacoexec::step_status::done);
    CHECK(std::ranges::equal(data, std::span(plain).first(decoder.progress().delivered_bytes_)));
    --limits.max_output_bytes_;
    CHECK(encode(limits).error_if()->code_ == errc::output_limit_exceeded);
    if (!data.empty()) {
      --limits.max_input_bytes_;
      CHECK(encode(limits).error_if()->code_ == errc::input_limit_exceeded);
    }
  }
}

TEST_CASE("DRL1 invalid block sizes leave source and destination untouched", "[encoder]")
{
  for (auto size : { std::size_t{ 0 }, codec::native_max_frame + 1 }) {
    dacoexec::test::page_source source{};
    dacoexec::test::bounded_sink sink{};
    auto const rejected = dacoexec::detail::rle::encode(source, sink, options{ .block_size_ = size }, {});
    REQUIRE(rejected.error_if());
    CHECK(*rejected.error_if() == failure{ errc::invalid_argument, field::limits });
    CHECK(source.calls_ == 0);
    CHECK(sink.calls_ == 0);
  }
}

TEST_CASE("Checked DEFLATE bits stop on the last byte and reject overflowing costs", "[encoder]")
{
  namespace raw = dacoexec::detail::deflate;
  constexpr auto maximum = std::numeric_limits<std::uint64_t>::max();
  raw::bit_count count{ .bits_ = maximum };
  CHECK(count.write(1, 1).error_if()->code_ == errc::numeric_overflow);
  CHECK(count.cost(0, true).error_if()->code_ == errc::numeric_overflow);
  CHECK(raw::stored_cost({ .offset_ = 0, .bytes_ = maximum }).error_if()->code_ == errc::numeric_overflow);

  std::array<std::byte, 1> wire{};
  for (auto limit : { std::uint64_t{ 1 }, maximum }) {
    dacoexec::test::bounded_sink sink{ .storage_ = wire };
    std::uint64_t written = 0;
    codec::encode_output destination{ sink, limit, written };
    raw::bit_writer writer(destination);
    REQUIRE(writer.write(3, 2).has_value());
    CHECK(writer.write_aligned(wire).error_if()->code_ == errc::invalid_argument);
    REQUIRE(writer.write_code(0, raw::octet).has_value());
    auto const status = writer.align();
    REQUIRE(status.error_if());
    CHECK(status.error_if()->code_ == (limit == maximum ? errc::io_error : errc::output_limit_exceeded));
    CHECK(written == 1);
    CHECK(sink.accepted_ == 1);
    CHECK(sink.calls_ == (limit == maximum ? 2U : 1U));
    CHECK(wire.front() == std::byte{ 3 });
  }
}

TEST_CASE("Checked block construction rejects oversized blocks and invalid match fields", "[encoder]")
{
  namespace raw = dacoexec::detail::deflate;
  using dacoexec::detail::lz77::token;
  raw::dynamic_codes codes;
  std::array<token, 1> invalid{ { { .length_ = 2, .distance_ = 1 } } };
  CHECK(codes.build(invalid).error_if()->field_ == field::match_length);
  invalid.front() = { .length_ = 3, .distance_ = std::numeric_limits<std::size_t>::max() };
  CHECK(codes.build(invalid).error_if()->field_ == field::match_distance);
  std::vector<std::byte> data(raw::max_block_size + 1);
  dacoexec::test::bounded_sink sink{};
  std::uint64_t total = 0;
  codec::encode_output destination{ sink, 1, total };
  raw::bit_writer writer(destination);
  raw::block_encoder blocks;
  auto const rejected = blocks(writer, data, true);
  REQUIRE(rejected.error_if());
  CHECK(rejected.error_if()->code_ == errc::invalid_argument);
  CHECK(sink.calls_ == 0);
}

TEST_CASE("Native DEFLATE handles separate EOF, one-byte reads and failed output", "[encoder]")
{
  namespace raw = dacoexec::deflate;
  std::array<std::byte, 4> input{};
  constexpr std::size_t capacity = 32;
  std::array<std::byte, capacity> archive{};
  auto remaining = std::span<std::byte const>(input);
  auto source = [&](std::span<std::byte> page) -> read_result {
    if (remaining.empty()) { return { .final_ = true }; }
    page.front() = remaining.front();
    remaining = remaining.subspan(1);
    return { .count_ = 1 };
  };
  dacoexec::deflate::encode_options const limits{
    .block_size_ = 2, .max_input_bytes_ = input.size(), .max_output_bytes_ = archive.size()
  };
  dacoexec::test::bounded_sink sink{ .storage_ = archive };
  auto const encoded = raw::encode(source, sink, limits, {});
  REQUIRE(encoded.value_if());
  CHECK(encoded.value_if()->blocks_ == 2);
  CHECK(encoded.value_if()->output_bytes_ == sink.accepted_);
  std::array<std::byte, 4> output{};
  dacoexec::deflate::decoder decoder;
  REQUIRE(decoder.reset({ .max_output_bytes_ = output.size() }).has_value());
  auto const done = decoder.step(std::span(archive).first(sink.accepted_), true, output, 128);
  REQUIRE(done.value_if());
  CHECK(*done.value_if() == dacoexec::step_status::done);
  CHECK(decoder.progress().delivered_bytes_ == input.size());
  CHECK(output == input);
  for (std::size_t size = 0; size < sink.accepted_; ++size) {
    remaining = input;
    dacoexec::test::bounded_sink partial{ .storage_ = std::span(archive).first(size) };
    auto const failed = raw::encode(source, partial, limits, {});
    REQUIRE(failed.error_if());
    CHECK(failed.error_if()->code_ == errc::io_error);
    CHECK(partial.accepted_ == size);
    CHECK(partial.calls_ == size + 1);
  }
}

namespace {
template<class Options> void check_native_contract(Options settings)
{
  using dacoexec::test::page_source;
  using dacoexec::test::bounded_sink;
  constexpr std::array input{ std::byte{ 1 }, std::byte{ 2 }, std::byte{ 3 }, std::byte{ 4 } };
  constexpr std::size_t capacity = 128;
  std::array<std::byte, capacity> wire{};
  settings.block_size_ = 3;
  settings.max_input_bytes_ = input.size();
  page_source source{ .remaining_ = input };
  bounded_sink full{ .storage_ = wire };
  auto const complete = encode(source, full, settings);
  REQUIRE(complete.value_if());
  REQUIRE(complete.value_if()->status_ == encode_status::complete);
  REQUIRE(complete.value_if()->output_bytes_ == full.accepted_);
  auto const size = full.accepted_;
  REQUIRE(size != 0);
  for (std::size_t cut = 0; cut < size; ++cut) {
    CAPTURE(cut);
    page_source reader{ .remaining_ = input };
    bounded_sink short_sink{ .storage_ = std::span(wire).first(cut) };
    auto const failed = encode(reader, short_sink, settings);
    REQUIRE(failed.error_if());
    CHECK(*failed.error_if() == failure{ errc::io_error, field::output });
    CHECK(short_sink.accepted_ == cut);
  }
  for (auto limit : { std::size_t{ 0 }, size - 1, size }) {
    CAPTURE(limit);
    page_source reader{ .remaining_ = input };
    bounded_sink sink{ .storage_ = wire };
    settings.max_output_bytes_ = limit;
    auto const status = encode(reader, sink, settings);
    CHECK(sink.accepted_ <= limit);
    if (limit == size) {
      REQUIRE(status.value_if());
      CHECK(status.value_if()->status_ == encode_status::complete);
      CHECK(sink.accepted_ == size);
    } else {
      REQUIRE(status.error_if());
      CHECK(*status.error_if() == failure{ errc::output_limit_exceeded, field::output });
    }
  }
  page_source broken{ .remaining_ = input, .fail_ = true };
  bounded_sink sink{ .storage_ = wire };
  auto const failed = encode(broken, sink, settings);
  REQUIRE(failed.error_if());
  CHECK(*failed.error_if() == failure{ errc::io_error, field::input });
  std::stop_source const stop;
  page_source reader{ .remaining_ = input };
  auto cancel = [&](auto page) -> read_result {
    static_cast<void>(stop.request_stop());
    return reader(page);
  };
  bounded_sink partial{ .storage_ = wire };
  auto const cancelled = encode(cancel, partial, settings, stop.get_token());
  REQUIRE(cancelled.value_if());
  CHECK(cancelled.value_if()->status_ == encode_status::cancelled);
  CHECK(cancelled.value_if()->output_bytes_ == partial.accepted_);
  CHECK(partial.accepted_ < size);
  settings.max_input_bytes_ = input.size() - 1;
  page_source limited{ .remaining_ = input };
  bounded_sink output{ .storage_ = wire };
  auto const exceeded = encode(limited, output, settings);
  REQUIRE(exceeded.error_if());
  CHECK(*exceeded.error_if() == failure{ errc::input_limit_exceeded, field::input });
}
}// namespace

TEST_CASE("Public native calls stop on short writes, cancellation and framing limits", "[encoder]")
{
  check_native_contract(dacoexec::rle::encode_options{});
  check_native_contract(dacoexec::ans::encode_options{});
  check_native_contract(dacoexec::arithmetic::encode_options{});
  check_native_contract(dacoexec::deflate::encode_options{});
  check_native_contract(dacoexec::zlib::encode_options{});
  check_native_contract(dacoexec::gzip::encode_options{});
}

TEST_CASE("Observed block decisions expose shortcut, tie and complete cost comparisons", "[encoder][trace]")
{
  namespace raw = dacoexec::detail::deflate;
  namespace tr = dacoexec::trace;
  constexpr raw::block_costs all_tied{ .fixed_ = 1, .stored_ = 1, .dynamic_ = 1 };
  constexpr raw::block_costs stored_tied{ .fixed_ = 2, .stored_ = 1, .dynamic_ = 1 };
  CHECK(all_tied.cheapest() == tr::block_mode::fixed);
  CHECK(all_tied.reason() == tr::reason::tie_break);
  CHECK(stored_tied.cheapest() == tr::block_mode::stored);
  CHECK(stored_tied.reason() == tr::reason::tie_break);
  constexpr std::size_t maximum = 64;
  std::array<std::byte, maximum> plain{};
  std::array<std::byte, maximum * 2> wire{};
  constexpr auto offset = 3U;
  for (std::size_t const size : { 0U, 1U, 2U, 3U, 64U }) {
    for (bool const final : { false, true }) {
      dacoexec::test::bounded_sink sink{ .storage_ = wire };
      std::uint64_t total = 0;
      codec::encode_output destination{ sink, wire.size(), total };
      raw::bit_writer writer(destination);
      REQUIRE(writer.write(0, offset).has_value());
      raw::block_encoder blocks;
      tr::choice decision{};
      unsigned calls = 0;
      auto collect = [&](tr::choice const &record) noexcept -> tr::control {
        ++calls;
        decision = record;
        return tr::control::proceed;
      };
      raw::choices observer(collect, 0);
      auto const status = blocks(writer, std::span(plain).first(size), final, observer);
      REQUIRE(status.has_value());
      CHECK(calls == 1);
      CHECK(decision.source_ == tr::interval{ 0, size });
      CHECK(decision.bit_offset_ == offset);
      CHECK(decision.block_ == 1);
      CHECK(decision.final_ == final);
      if (size < 3) {
        CHECK(decision.reason_ == tr::reason::short_input);
        CHECK(decision.mode_ == tr::block_mode::fixed);
        CHECK(!decision.fixed_);
        CHECK(!decision.stored_);
        CHECK(!decision.dynamic_);
        continue;
      }
      REQUIRE(decision.fixed_);
      REQUIRE(decision.stored_);
      REQUIRE(decision.dynamic_);
      constexpr auto missing = std::numeric_limits<std::uint64_t>::max();
      raw::block_costs const costs{ .fixed_ = decision.fixed_.value_or(missing),
        .stored_ = decision.stored_.value_or(missing),
        .dynamic_ = decision.dynamic_.value_or(missing) };
      CHECK(decision.mode_ == costs.cheapest());
      CHECK(decision.reason_ == costs.reason());
      if (final) { REQUIRE(writer.align().has_value()); }
      CHECK(writer.position() - offset == std::min({ costs.fixed_, costs.stored_, costs.dynamic_ }));
    }
  }
}

TEST_CASE("Choice positions check wrapper coordinates before reporting", "[encoder][trace]")
{
  namespace raw = dacoexec::detail::deflate;
  namespace tr = dacoexec::trace;
  bool called = false;
  auto observe = [&](tr::choice const &) noexcept -> tr::control {
    called = true;
    return tr::control::proceed;
  };
  raw::choices collector(observe, 1);
  auto const overflow = collector.decide(std::numeric_limits<std::uint64_t>::max(), {}, true);
  REQUIRE(overflow.error_if());
  CHECK(overflow.error_if()->code_ == errc::numeric_overflow);
  CHECK(!called);
}

namespace {
template<std::size_t header, std::size_t trailer> void check_choices(auto options)
{
  namespace tr = dacoexec::trace;
  using dacoexec::test::page_source;
  using dacoexec::test::bounded_sink;
  constexpr std::size_t size = 31;
  constexpr std::size_t space = 256;
  constexpr std::size_t octet = 8;
  std::array<std::byte, size> input{};
  for (std::size_t i = 0; i < input.size(); ++i) { input.at(i) = static_cast<std::byte>(i * octet); }
  std::array<std::byte, space> expected{};
  std::array<std::byte, space> actual{};
  for (auto const block : { 1U, 2U, 3U, 7U, 31U }) {
    options.block_size_ = block;
    page_source ordinary{ .remaining_ = input };
    bounded_sink full{ .storage_ = expected };
    auto const baseline = encode(ordinary, full, options);
    REQUIRE(baseline.value_if());
    std::array<tr::choice, size> decisions{};
    auto pending = std::span(decisions).subspan(0);
    auto inspect = [&](tr::choice const &decision) noexcept -> tr::control {
      if (pending.empty()) { return tr::control::cancel; }
      pending.front() = decision;
      pending = pending.subspan(1);
      return tr::control::proceed;
    };
    page_source source{ .remaining_ = input };
    bounded_sink sink{ .storage_ = actual };
    auto const observed = encode(source, sink, options, inspect);
    REQUIRE(observed.value_if());
    auto const &stats = *observed.value_if();
    CHECK(stats.status_ == encode_status::complete);
    CHECK(stats.input_bytes_ == baseline.value_if()->input_bytes_);
    CHECK(stats.output_bytes_ == baseline.value_if()->output_bytes_);
    CHECK(stats.blocks_ == baseline.value_if()->blocks_);
    CHECK(stats.members_ == baseline.value_if()->members_);
    CHECK(sink.accepted_ == full.accepted_);
    CHECK(std::ranges::equal(std::span(actual).first(sink.accepted_), std::span(expected).first(full.accepted_)));
    REQUIRE(stats.blocks_ == decisions.size() - pending.size());
    auto const recorded = std::span(decisions).first(decisions.size() - pending.size());
    REQUIRE(!recorded.empty());
    CHECK(recorded.front().bit_offset_ == header * octet);
    CHECK(recorded.back().source_.end_ == input.size());
    for (std::size_t index = 0; index < recorded.size(); ++index) {
      auto const &choice = decisions.at(index);
      CHECK(choice.block_ == index + 1);
      CHECK(choice.source_.begin_ == index * block);
      CHECK(choice.source_.end_ == std::min(input.size(), (index + 1) * block));
      CHECK(choice.final_ == (index + 1 == recorded.size()));
      auto const offset = static_cast<std::size_t>(choice.bit_offset_);
      auto const byte = offset / octet;
      auto const word =
        std::to_integer<unsigned>(actual.at(byte)) | (std::to_integer<unsigned>(actual.at(byte + 1)) << octet);
      constexpr auto flags = 7U;
      CHECK(((word >> (offset % octet)) & flags)
            == ((static_cast<unsigned>(choice.mode_) << 1U) | static_cast<unsigned>(choice.final_)));
      if (choice.fixed_) {
        auto const end = choice.final_ ? (sink.accepted_ - trailer) * octet : decisions.at(index + 1).bit_offset_;
        constexpr auto missing = std::numeric_limits<std::uint64_t>::max();
        CHECK(
          end - offset
          == std::min(
            { choice.fixed_.value_or(missing), choice.stored_.value_or(missing), choice.dynamic_.value_or(missing) }));
      }
    }

    unsigned calls = 0;
    auto silence = [&](tr::choice const &) noexcept -> tr::control {
      ++calls;
      return tr::control::suppress;
    };
    page_source again{ .remaining_ = input };
    bounded_sink replay{ .storage_ = actual };
    auto const suppressed = encode(again, replay, options, silence);
    REQUIRE(suppressed.value_if());
    CHECK(suppressed.value_if()->status_ == encode_status::complete);
    CHECK(calls == 1);
    CHECK(replay.accepted_ == full.accepted_);
    CHECK(std::ranges::equal(std::span(actual).first(replay.accepted_), std::span(expected).first(full.accepted_)));
  }

  options.block_size_ = 2;
  for (std::size_t const stop : { 1U, 2U }) {
    std::size_t calls = 0;
    auto cancel = [&](tr::choice const &) noexcept -> tr::control {
      return ++calls == stop ? tr::control::cancel : tr::control::proceed;
    };
    page_source source{ .remaining_ = input };
    bounded_sink sink{ .storage_ = actual };
    auto const status = encode(source, sink, options, cancel);
    REQUIRE(status.value_if());
    CHECK(status.value_if()->status_ == encode_status::cancelled);
    CHECK(status.value_if()->blocks_ == stop - 1);
    CHECK(status.value_if()->members_ == 0);
    CHECK(status.value_if()->input_bytes_ == (stop * 2) + 1);
    CHECK(status.value_if()->output_bytes_ == sink.accepted_);
    if (stop == 1) { CHECK(sink.accepted_ == header); }
    CHECK(calls == stop);
  }

  unsigned decisions = 0;
  auto observe = [&](tr::choice const &) noexcept -> tr::control {
    ++decisions;
    return tr::control::proceed;
  };
  page_source source{ .remaining_ = input };
  bounded_sink partial{ .storage_ = std::span(actual).first(header + 1) };
  auto const failed = encode(source, partial, options, observe);
  REQUIRE(failed.error_if());
  CHECK(failed.error_if()->code_ == errc::io_error);
  CHECK(partial.accepted_ == header + 1);
  CHECK(decisions == 1);
}
}// namespace

TEST_CASE("Encoder choices precede writes at absolute wrapper coordinates", "[encoder][trace]")
{
  static_assert(
    !dacoexec::trace::choice_observer<decltype([](dacoexec::trace::choice const &) -> dacoexec::trace::control {
      return dacoexec::trace::control::proceed;
    })>);
  constexpr std::size_t zlib_header = 2;
  constexpr std::size_t zlib_trailer = 4;
  constexpr std::size_t gzip_header = 10;
  constexpr std::size_t gzip_trailer = 8;
  check_choices<0, 0>(dacoexec::deflate::encode_options{});
  check_choices<zlib_header, zlib_trailer>(dacoexec::zlib::encode_options{});
  check_choices<gzip_header, gzip_trailer>(dacoexec::gzip::encode_options{});
}
