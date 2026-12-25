#include "cmake/strict/huffman_cases.hpp"
#include "support/archive_schedules.hpp"
#include "support/host_io.hpp"
#include <array>
#include <catch2/catch_test_macros.hpp>
#include <cstddef>
#include <cstdint>
#include <dacoexec/detail/codec/native_fields.hpp>
#include <dacoexec/detail/huffman/canonical_impl.hpp>
#include <dacoexec/detail/huffman/input_frame.hpp>
#include <dacoexec/detail/huffman/input_table.hpp>
#include <dacoexec/detail/huffman/pack.hpp>
#include <dacoexec/detail/huffman/payload.hpp>
#include <dacoexec/detail/huffman/types.hpp>
#include <dacoexec/encoder.hpp>
#include <dacoexec/errc.hpp>
#include <dacoexec/huffman.hpp>
#include <dacoexec/result.hpp>
#include <limits>
#include <span>
#include <stop_token>
#include <vector>

namespace {
namespace dhf = dacoexec::detail::huffman;
}

// NOLINTBEGIN(cppcoreguidelines-avoid-magic-numbers,readability-magic-numbers)
TEST_CASE("DHF1 canonical words match hand-assigned MSB codes and reject malformed trees", "[dhf1]")
{
  dhf::canonical_words words{};
  dhf::code_length_table widths{};
  auto invalid = [&]() -> void {
    auto const previous = words;
    auto const status = dhf::checked_words(widths, words, 168);
    REQUIRE(status.error_if());
    CHECK(*status.error_if() == dacoexec::failure{ dacoexec::errc::invalid_frame, dacoexec::field::literal_tree, 168 });
    CHECK(words == previous);
  };
  invalid();
  widths.back() = 1;
  REQUIRE(dhf::checked_words(widths, words, 168).has_value());
  CHECK(words.back() == dhf::codeword{ .bits_ = 0, .length_ = 1 });
  widths.back() = 2;
  invalid();
  widths.front() = 3;
  invalid();
  widths = { 3, 1, 3, 2 };
  REQUIRE(dhf::checked_words(widths, words, 168).has_value());
  CHECK(words.at(0) == dhf::codeword{ .bits_ = 6, .length_ = 3 });
  CHECK(words.at(1) == dhf::codeword{ .bits_ = 0, .length_ = 1 });
  CHECK(words.at(2) == dhf::codeword{ .bits_ = 7, .length_ = 3 });
  CHECK(words.at(3) == dhf::codeword{ .bits_ = 2, .length_ = 2 });
  widths.back() = 1;
  invalid();
  widths.back() = 33;
  invalid();
  widths = {};
  for (std::size_t index = 0; index != 32; ++index) { widths.at(index) = static_cast<std::uint8_t>(index + 1); }
  widths.back() = 32;
  REQUIRE(dhf::checked_words(widths, words, 168).has_value());
  CHECK(words.back().bits_ == std::numeric_limits<std::uint32_t>::max());
  widths.fill(8);
  REQUIRE(dhf::checked_words(widths, words, 168).has_value());
  for (std::size_t index = 0; index != words.size(); ++index) { CHECK(words.at(index).bits_ == index); }
}

TEST_CASE("DHF1 prefix traversal resumes across the full width and checks unused low bits", "[dhf1]")
{
  dhf::input_table tree;
  dhf::code_length_table widths{};
  for (std::size_t index = 0; index != 32; ++index) { widths.at(index) = static_cast<std::uint8_t>(index + 1); }
  widths.back() = 32;
  REQUIRE(tree.build(widths, 168).has_value());
  std::array<std::byte, 2> output{};
  std::span<std::byte> remaining(output);
  // 0 is symbol zero. The following 32 one bits form symbol 255.
  std::uint64_t position = 0;
  REQUIRE(tree.expand(std::byte{ 127 }, position, remaining).has_value());
  for (std::uint64_t index = 1; index < 4; ++index) {
    REQUIRE(tree.expand(std::byte{ 255 }, position, remaining).has_value());
    CHECK(remaining.size() == 1);
  }
  REQUIRE(tree.expand(std::byte{ 128 }, position, remaining).has_value());
  CHECK(remaining.empty());
  CHECK(output.front() == std::byte{ 0 });
  CHECK(output.back() == std::byte{ 255 });
  auto const extra = tree.expand(std::byte{ 0 }, position, remaining);
  REQUIRE(extra.error_if());
  CHECK(*extra.error_if() == dacoexec::failure{ dacoexec::errc::invalid_payload, dacoexec::field::padding, 40 });

  widths = {};
  widths.at(65) = 1;
  for (unsigned value = 0; value < 256; ++value) {
    REQUIRE(tree.build(widths, 168).has_value());
    remaining = output;
    position = 2216;
    auto const status = tree.expand(static_cast<std::byte>(value), position, remaining);
    if (value == 0) {
      REQUIRE(status.has_value());
      CHECK(output.front() == std::byte{ 'A' });
      CHECK(output.back() == std::byte{ 'A' });
    } else {
      REQUIRE(status.error_if());
      auto first = (value & 64U) != 0 ? 1U : 2U;
      if ((value & 128U) != 0) { first = 0; }
      CHECK(status.error_if()->bit_offset_ == 2216 + first);
      CHECK(position == (first == 2 ? 2224 : 2217 + first));
      CHECK(status.error_if()->field_ == (first == 2 ? dacoexec::field::padding : dacoexec::field::body));
    }
  }
  widths.fill(8);
  REQUIRE(tree.build(widths, 168).has_value());
  for (unsigned value = 0; value < 256; ++value) {
    remaining = output;
    position = 2216;
    REQUIRE(tree.expand(static_cast<std::byte>(value), position, remaining).has_value());
    CHECK(output.front() == static_cast<std::byte>(value));
    CHECK(remaining.size() == 1);
  }
}

TEST_CASE("DHF1 verified frame schedules survive every short split, truncation and bit flip", "[dhf1]")
{
  using decoder = dhf::input_decoder;
  namespace checks = dacoexec::test;
  REQUIRE(checks::huffman_checks() == 0);
  constexpr auto seed = 0x9fe50c4eU;
  for (unsigned const flip : { 0U, 1U }) {
    auto sample = checks::dhf_wire;
    sample.at(277) ^= static_cast<unsigned char>(flip);
    auto const wire = std::as_bytes(std::span(sample));
    for (std::size_t split = 0; split <= wire.size(); ++split) {
      REQUIRE(checks::compare_archive_schedules<decoder>(wire, seed, split, 4));
      REQUIRE(checks::compare_archive_schedules<decoder>(wire, seed, split, 3));
    }
  }
  auto const wire = std::as_bytes(std::span(checks::dhf_wire));
  for (std::size_t size = 0; size < wire.size(); ++size) {
    auto const prefix = wire.first(size);
    REQUIRE(checks::check_archive_input<decoder>(prefix));
    decoder checked;
    std::array<std::byte, 4> scratch{};
    std::array<std::byte, 4> output{};
    REQUIRE(checked.reset({ .max_frame_size_ = 4 }, scratch).has_value());
    auto const status = checked.step(prefix, true, output, 16);
    REQUIRE(status.error_if());
    CHECK(status.error_if()->code_ == dacoexec::errc::truncated_archive);
    CHECK(status.error_if()->bit_offset_ == size * 8);
    CHECK(checked.progress().written_ == (size < 278 ? 0U : 4U));
  }
  for (std::size_t bit = 0; bit < wire.size() * 8; ++bit) {
    auto sample = checks::dhf_wire;
    sample.at(bit / 8) ^= static_cast<unsigned char>(1U << (bit % 8));
    REQUIRE(checks::check_archive_input<decoder>(std::as_bytes(std::span(sample))));
  }
}

TEST_CASE("DHF1 MSB packing matches golden bytes and never crosses its output span", "[dhf1]")
{
  using dacoexec::errc;
  dhf::canonical_words words{};
  dhf::code_length_table widths{};
  widths.at('A') = 1;
  widths.at('B') = 2;
  widths.at('C') = 3;
  widths.at('D') = 3;
  REQUIRE(dhf::checked_words(widths, words, 0).has_value());
  auto const sample = std::as_bytes(std::span("AAAAABBCD").first(9));
  std::array<std::byte, 3> bytes{};
  bytes.fill(std::byte{ 0xff });
  auto const small = dhf::pack_words(sample, words, std::span(bytes).first(1));
  REQUIRE(small.error_if());
  CHECK(small.error_if()->code_ == errc::capacity_exceeded);
  CHECK(bytes.at(1) == std::byte{ 0xff });
  REQUIRE(dhf::pack_words(sample, words, std::span(bytes).first(2)).has_value());
  CHECK(bytes == std::array{ std::byte{ 5 }, std::byte{ 0x6e }, std::byte{ 0xff } });
  CHECK_FALSE(dhf::pack_words(sample, words, bytes).has_value());
  for (auto bad :
    { dhf::codeword{}, dhf::codeword{ .bits_ = 2, .length_ = 1 }, dhf::codeword{ .bits_ = 1, .length_ = 33 } }) {
    words.at('A') = bad;
    auto const status = dhf::pack_words(sample, words, std::span(bytes).first(2));
    REQUIRE(status.error_if());
    CHECK(status.error_if()->code_ == errc::invalid_argument);
  }
  words.at('A') = { .bits_ = 1, .length_ = 1 };
  words.at('B') = { .bits_ = 0xffffffffU, .length_ = 32 };
  std::array<std::byte, 5> wide{};
  wide.fill(std::byte{ 0xff });
  REQUIRE(dhf::pack_words(std::as_bytes(std::span("AB").first(2)), words, wide).has_value());
  CHECK(wide == std::array{ std::byte{ 255 }, std::byte{ 255 }, std::byte{ 255 }, std::byte{ 255 }, std::byte{ 128 } });
}

TEST_CASE("DHF1 chooses RAW for ties and reuses a bounded packed candidate", "[dhf1]")
{
  using kind = dacoexec::detail::codec::native_kind;
  dhf::packed_candidate candidate;
  CHECK_FALSE(candidate.build({}).has_value());
  for (auto size : { 293U, 294U, 4096U, 1U }) {
    std::vector<std::byte> input(size, std::byte{ 'x' });
    auto const status = candidate.build(input);
    REQUIRE(status.value_if());
    if (size <= 293) {
      CHECK(*status.value_if() == kind::raw);
      CHECK(candidate.payload_.empty());
    } else {
      CHECK(*status.value_if() == kind::compressed);
      CHECK(candidate.payload_ == std::vector<std::byte>((size + 7) / 8));
      CHECK(candidate.metadata().size() == 256);
      CHECK(candidate.widths_.at('x') == 1);
    }
  }
  std::vector<std::byte> uniform(4096);
  for (std::size_t index = 0; index < uniform.size(); ++index) { uniform.at(index) = static_cast<std::byte>(index); }
  auto const status = candidate.build(uniform);
  REQUIRE(status.value_if());
  CHECK(*status.value_if() == kind::raw);
  CHECK(candidate.payload_.empty());
}

TEST_CASE("DHF1 preflights bounded source, metadata, payload and END writes", "[dhf1]")
{
  namespace test = dacoexec::test;
  using dacoexec::encode_status;
  using dacoexec::errc;
  std::array<std::byte, 294> plain{};
  std::array<std::byte, 327> wire{};
  using test::bounded_sink;
  using test::page_source;
  auto run = [&](dacoexec::huffman::encode_options options) -> auto {
    page_source input{ .remaining_ = plain };
    bounded_sink sink{ .storage_ = wire };
    return dacoexec::huffman::encode(input, sink, options, {});
  };
  auto const exact =
    run({ .block_size_ = plain.size(), .max_input_bytes_ = plain.size(), .max_output_bytes_ = wire.size() });
  REQUIRE(exact.value_if());
  CHECK(exact.value_if()->frames_ == 1);
  CHECK(exact.value_if()->input_bytes_ == plain.size());
  CHECK(exact.value_if()->output_bytes_ == wire.size());
  CHECK(exact.value_if()->status_ == encode_status::complete);
  CHECK(wire.at(8) == std::byte{ 1 });
  CHECK(wire.at(21) == std::byte{ 1 });
  std::array<std::byte, 294> scratch{};
  std::array<std::byte, 294> output{};
  output.fill(std::byte{ 1 });
  dhf::input_decoder decoder;
  REQUIRE(decoder.reset({ plain.size(), plain.size() }, scratch).has_value());
  REQUIRE(decoder.step(wire, true, output, 1024).has_value());
  CHECK(decoder.progress().complete_);
  CHECK(output == plain);
  auto const short_input =
    run({ .block_size_ = plain.size(), .max_input_bytes_ = plain.size() - 1, .max_output_bytes_ = wire.size() });
  REQUIRE(short_input.error_if());
  CHECK(short_input.error_if()->code_ == errc::input_limit_exceeded);
  for (auto cap : { 7U, 20U, 276U, 313U, 326U }) {
    auto const short_output =
      run({ .block_size_ = plain.size(), .max_input_bytes_ = plain.size(), .max_output_bytes_ = cap });
    REQUIRE(short_output.error_if());
    CHECK(short_output.error_if()->code_ == errc::output_limit_exceeded);
    page_source source{ .remaining_ = plain };
    bounded_sink sink{ .storage_ = std::span(wire).first(cap) };
    auto const failed = dacoexec::huffman::encode(source, sink, {}, {});
    REQUIRE(failed.error_if());
    CHECK(failed.error_if()->code_ == errc::io_error);
    CHECK(sink.accepted_ == cap);
  }
  for (auto size : { 0U, (16U << 20U) + 1U }) {
    auto const bad = run({ .block_size_ = size });
    REQUIRE(bad.error_if());
    CHECK(bad.error_if()->code_ == errc::invalid_argument);
  }
  // Stop after the first compressed payload. No read of the next frame
  // and no END write are permitted once the callback requests stop.
  std::stop_source stop;
  std::array<std::byte, 588> two{};
  page_source source{ .remaining_ = two };
  std::array<std::byte, 327> prefix{};
  bounded_sink target{ .storage_ = prefix };
  auto write = [&](std::span<std::byte const> bytes) -> dacoexec::write_result {
    auto const wrote = target(bytes);
    if (target.accepted_ == 314) { stop.request_stop(); }
    return wrote;
  };
  auto const cancelled = dacoexec::huffman::encode(source, write, { .block_size_ = plain.size() }, stop.get_token());
  REQUIRE(cancelled.value_if());
  CHECK(cancelled.value_if()->status_ == encode_status::cancelled);
  CHECK(cancelled.value_if()->frames_ == 1);
  CHECK(cancelled.value_if()->input_bytes_ == plain.size());
  CHECK(cancelled.value_if()->output_bytes_ == 314);
  CHECK(source.calls_ == 1);
  CHECK(target.accepted_ == 314);
  page_source failed_source{ .remaining_ = std::span(two).first(3), .fail_ = true };
  bounded_sink untouched{ .storage_ = prefix };
  auto const failed_read = dacoexec::huffman::encode(failed_source, untouched, { .block_size_ = plain.size() });
  REQUIRE(failed_read.error_if());
  CHECK(failed_read.error_if()->code_ == errc::io_error);
  CHECK(failed_source.calls_ == 2);
  CHECK(untouched.accepted_ == 8);
}

// NOLINTEND(cppcoreguidelines-avoid-magic-numbers,readability-magic-numbers)
