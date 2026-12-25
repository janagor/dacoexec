#include "support/deflate_fields.hpp"
#include "support/encode_cases.hpp"
#include "support/field_checks.hpp"
#include "support/stream_cases.hpp"
#include <algorithm>
#include <array>
#include <catch2/catch_message.hpp>
#include <catch2/catch_test_macros.hpp>
#include <cstddef>
#include <dacoexec/decoder.hpp>
#include <dacoexec/deflate.hpp>
#include <dacoexec/detail/codec/step.hpp>
#include <dacoexec/detail/deflate/bits.hpp>
#include <dacoexec/detail/deflate/codes.hpp>
#include <dacoexec/detail/deflate/decode_table.hpp>
#include <dacoexec/detail/deflate/dynamic.hpp>
#include <dacoexec/detail/deflate/encode.hpp>
#include <dacoexec/detail/deflate/huffman.hpp>
#include <dacoexec/detail/deflate/input_bits.hpp>
#include <dacoexec/detail/deflate/matches.hpp>
#include <dacoexec/detail/deflate/payload.hpp>
#include <dacoexec/detail/io/output_sink.hpp>
#include <dacoexec/detail/lz77/matcher.hpp>
#include <dacoexec/errc.hpp>
#include <dacoexec/error.hpp>
#include <iterator>
#include <random>
#include <ranges>
#include <span>
#include <sstream>
#include <stdexcept>
#include <string>
#include <vector>

namespace {
using dacoexec::test::field_value;
namespace impl = dacoexec::detail::deflate;
namespace raw = dacoexec::deflate;
namespace host = dacoexec::test;
using bytes = std::vector<std::byte>;
using dacoexec::detail::io::iterator_sink;
using dacoexec::errc;

auto stored(bytes const &plain, std::size_t block_size) -> bytes
{
  bytes result;
  iterator_sink sink(std::back_inserter(result));
  impl::bit_writer output(sink);
  auto remaining = std::span(plain);
  do {
    auto block = remaining.first(std::min(block_size, remaining.size()));
    remaining = remaining.subspan(block.size());
    REQUIRE(impl::write_stored(output, block, remaining.empty()).has_value());
  } while (!remaining.empty());
  CHECK(output.position() == result.size() * impl::octet);
  CHECK(host::valid_stream<raw::decoder>(result) == plain);
  return result;
}
}// namespace

TEST_CASE("DEFLATE stored writer splits at LEN and marks only the last block", "[deflate]")
{
  constexpr auto limit = impl::max_block_size;
  constexpr std::size_t header = 5;
  CHECK(stored({}, limit) == bytes{ std::byte{ 1 }, std::byte{}, std::byte{}, std::byte{ 255 }, std::byte{ 255 } });
  for (auto size : { limit - 1, limit, limit + 1, limit * 2 }) {
    CAPTURE(size);
    auto const encoded = stored(bytes(size, std::byte{ 0x42 }), limit);
    CHECK(encoded.front() == std::byte{ size <= limit });
    if (size >= limit) {
      CHECK(encoded.at(1) == std::byte{ 255 });
      CHECK(encoded.at(2) == std::byte{ 255 });
      CHECK(encoded.at(3) == std::byte{});
      CHECK(encoded.at(4) == std::byte{});
    }
    if (size > limit) { CHECK(encoded.at(header + limit) == std::byte{ 1 }); }
  }
  bytes result;
  iterator_sink sink(std::back_inserter(result));
  impl::bit_writer output(sink);
  REQUIRE(output.write(1, 1).has_value());
  REQUIRE(impl::write_stored(output, {}, true).has_value());
  CHECK(result.front() == std::byte{ 3 });
  CHECK(dacoexec::test::field_error(impl::write_stored(output, bytes(limit + 1), true)) == errc::invalid_argument);
}

namespace {
using dacoexec::detail::lz77::token;

auto automatic(bytes const &plain, std::size_t block_size) -> bytes
{
  bytes result;
  iterator_sink sink(std::back_inserter(result));
  auto const stats = host::encode_checked(plain, sink, raw::encode_options{ .block_size_ = block_size });
  CHECK(stats.output_bytes_ == result.size());
  CHECK(host::valid_stream<raw::decoder>(result) == plain);
  return result;
}
}// namespace

TEST_CASE("DEFLATE fixed codes use 285 for length 258 and preserve field order", "[deflate]")
{
  constexpr std::size_t match_length = 258;
  constexpr unsigned max_symbol = 285;
  constexpr auto value = std::byte{ 'A' };
  std::vector<token> const tokens{ { .literal_ = value }, { .length_ = match_length, .distance_ = 1 } };
  bytes result;
  iterator_sink sink(std::back_inserter(result));
  impl::bit_writer output(sink);
  REQUIRE(impl::write_fixed(output, tokens, true).has_value());
  REQUIRE(output.align().has_value());
  CHECK(host::valid_stream<raw::decoder>(result) == bytes(match_length + 1, value));
  dacoexec::test::deflate_fields input(result);
  CHECK(field_value(input.read(3)) == 3);
  CHECK(field_value(input.symbol(impl::fixed_literals.table())) == std::to_integer<unsigned>(value));
  CHECK(field_value(input.symbol(impl::fixed_literals.table())) == max_symbol);
  CHECK(field_value(input.symbol(impl::fixed_distances.table())) == 0);
  CHECK(field_value(input.symbol(impl::fixed_literals.table())) == impl::end_of_block);
}

TEST_CASE("DEFLATE costs include stored alignment and final compressed padding", "[deflate]")
{
  constexpr std::size_t plain_size = 300;
  std::vector<token> const tokens{ { .literal_ = std::byte{ 240 } }, { .length_ = 127, .distance_ = 503 } };
  for (unsigned offset = 0; offset < impl::octet; ++offset) {
    for (bool const final : { false, true }) {
      CAPTURE(offset, final);
      bytes result;
      iterator_sink sink(std::back_inserter(result));
      impl::bit_writer fixed(sink);
      REQUIRE(fixed.write(0, offset).has_value());
      REQUIRE(impl::write_fixed(fixed, tokens, final).has_value());
      if (final) { REQUIRE(fixed.align().has_value()); }
      CHECK(field_value(impl::fixed_cost(offset, tokens, final)) == fixed.position() - offset);
      impl::dynamic_codes codes;
      REQUIRE(codes.build(tokens).has_value());
      impl::bit_writer dynamic(sink);
      REQUIRE(dynamic.write(0, offset).has_value());
      REQUIRE(impl::write_dynamic(dynamic, tokens, codes, final).has_value());
      if (final) { REQUIRE(dynamic.align().has_value()); }
      CHECK(field_value(impl::dynamic_cost(offset, tokens, codes, final)) == dynamic.position() - offset);
      impl::bit_writer plain(sink);
      REQUIRE(plain.write(0, offset).has_value());
      REQUIRE(impl::write_stored(plain, bytes(plain_size), final).has_value());
      CHECK(field_value(impl::stored_cost({ .offset_ = offset, .bytes_ = plain_size })) == plain.position() - offset);
    }
  }
}

TEST_CASE("DEFLATE prefers fixed on ties and matches across stored blocks", "[deflate]")
{
  // 30 distinct nine-bit literals plus 10 header and end bits tie a stored block.
  // Space them apart to prevent a compact dynamic header from winning.
  constexpr std::size_t tie_size = 30;
  constexpr unsigned highest = 255;
  constexpr std::byte first_long{ 144 };
  bytes high;
  for (std::size_t i = 0; i < tie_size; ++i) { high.push_back(static_cast<std::byte>(highest - (2 * i))); }
  CHECK((automatic(high, tie_size).front() & std::byte{ 7 }) == std::byte{ 3 });
  high.push_back(first_long);
  CHECK((automatic(high, high.size()).front() & std::byte{ 7 }) == std::byte{ 1 });
  bytes twice = high;
  twice.insert(twice.end(), high.begin(), high.end());
  auto const encoded = automatic(twice, high.size());
  dacoexec::test::deflate_fields input(encoded);
  REQUIRE(field_value(input.read(3)) == 0);
  REQUIRE(input.align().has_value());
  REQUIRE(field_value(input.read(impl::max_field_bits)) == high.size());
  static_cast<void>(field_value(input.read(impl::max_field_bits)));
  for (auto value : high) { CHECK(field_value(input.read(8)) == std::to_integer<unsigned>(value)); }
  REQUIRE(field_value(input.read(3)) == 3);
  CHECK(
    field_value(input.match(impl::lengths, field_value(input.symbol(impl::fixed_literals.table())))) == high.size());
  CHECK(
    field_value(input.match(impl::distances, field_value(input.symbol(impl::fixed_distances.table())))) == high.size());
  CHECK(field_value(input.symbol(impl::fixed_literals.table())) == impl::end_of_block);
}

namespace {
struct collecting_sink
{
  bytes output_;

  void write(std::span<std::byte const> chunk) { output_.insert(output_.end(), chunk.begin(), chunk.end()); }
};

struct throwing_sink
{
  static void write([[maybe_unused]] std::span<std::byte const> chunk) { throw std::runtime_error("sink"); }
};

void round_trip(bytes const &plain, raw::encode_options options = {})
{
  auto const encoded = host::encode_bytes<raw::encode_options>(plain, options);
  collecting_sink sink;
  auto const stats = host::encode_checked(plain, sink, options);
  CHECK(sink.output_ == encoded);
  CHECK(stats.input_bytes_ == plain.size());
  CHECK(stats.output_bytes_ == encoded.size());
  CHECK(stats.blocks_ == std::max(std::size_t{ 1 }, (plain.size() + options.block_size_ - 1) / options.block_size_));
  bytes decoded;
  auto const inverse = host::checked_stats(
    host::read_stream<raw::decoder>(encoded, std::back_inserter(decoded), { .max_output_bytes_ = plain.size() }));
  CHECK(decoded == plain);
  CHECK(inverse.blocks_ == stats.blocks_);
  CHECK(inverse.output_bytes_ == stats.input_bytes_);
  CHECK(inverse.input_bytes_ == stats.output_bytes_);
}
}// namespace

TEST_CASE("Raw DEFLATE round trips boundaries and counts empty and partial blocks", "[deflate]")
{
  constexpr std::size_t split = 257;
  constexpr std::size_t window = 32768;
  constexpr std::size_t maximum = 65535;
  constexpr std::size_t zero = 0;
  constexpr std::size_t one = 1;
  CHECK(raw::encode_options{}.block_size_ == maximum);
  CHECK(host::encode_bytes<raw::encode_options>(bytes{}) == bytes{ std::byte{ 3 }, std::byte{} });
  for (auto size : { zero, one, window, maximum - 1, maximum, maximum + 1, (maximum * 2) + 1 }) {
    CAPTURE(size);
    round_trip(bytes(size, std::byte{ 'R' }));
  }
  bytes alphabet;
  for (unsigned i = 0; i < impl::end_of_block; ++i) { alphabet.push_back(static_cast<std::byte>(i)); }
  round_trip(alphabet, { .block_size_ = one });
  round_trip(alphabet, { .block_size_ = maximum });
  bytes alternating(split * 3);
  for (std::size_t i = 0; i < alternating.size(); ++i) { alternating.at(i) = static_cast<std::byte>(i % 2); }
  round_trip(alternating, { .block_size_ = split });
  alternating.push_back(std::byte{});
  round_trip(alternating, { .block_size_ = split });
}

TEST_CASE("Raw DEFLATE selects stored, dynamic and fixed blocks in a single stream", "[deflate]")
{
  constexpr unsigned seed = 1951;
  constexpr std::size_t count = 4096;
  std::mt19937 engine(seed);
  bytes noise(count);
  std::ranges::generate(noise, [&]() -> std::byte { return static_cast<std::byte>(engine()); });
  round_trip(noise);
  CHECK((host::encode_bytes<raw::encode_options>(noise).front() & std::byte{ 7 }) == std::byte{ 1 });
  constexpr std::size_t short_size = 64;
  constexpr std::byte final_dynamic{ 5 };
  bytes const skewed(count, std::byte{ 'A' });
  CHECK((host::encode_bytes<raw::encode_options>(bytes(short_size, skewed.front())).front() & std::byte{ 7 })
        == std::byte{ 3 });
  CHECK((host::encode_bytes<raw::encode_options>(skewed).front() & std::byte{ 7 }) == final_dynamic);

  bytes mixed = noise;
  mixed.insert(mixed.end(), skewed.begin(), skewed.end());
  mixed.push_back(std::byte{ '!' });
  auto const encoded = automatic(mixed, count);
  raw::decoder decoder;
  REQUIRE(decoder.reset({ .max_output_bytes_ = mixed.size() }).has_value());
  auto wire = std::span(encoded);
  bytes output(mixed.size());
  auto remaining = std::span(output);
  constexpr std::array expected{ 0U, 4U, 3U };
  std::size_t blocks = 0;
  constexpr std::size_t transitions_per_byte = 128;
  for (std::size_t calls = 0; calls < transitions_per_byte * (mixed.size() + encoded.size()); ++calls) {
    auto const step = decoder.step(wire, true, remaining, 1);
    REQUIRE(step.has_value());
    auto const progress = decoder.progress();
    wire = wire.subspan(progress.consumed_);
    remaining = remaining.subspan(progress.written_);
    if (progress.blocks_ != blocks) {
      auto const start = blocks == 0 ? 0 : progress.bit_offset_ - 3;
      unsigned header = 0;
      for (unsigned bit = 0; bit < 3; ++bit) {
        auto const index = start + bit;
        header |= ((std::to_integer<unsigned>(encoded.at(index / impl::octet)) >> (index % impl::octet)) & 1U) << bit;
      }
      REQUIRE(header == expected.at(blocks));
      ++blocks;
    }
    if (*step.value_if() == dacoexec::step_status::done) { break; }
  }
  CHECK(decoder.progress().complete_);
  CHECK(blocks == expected.size());
  CHECK(output == mixed);
}

TEST_CASE("Raw DEFLATE accepts byte sources and incremental destinations", "[deflate]")
{
  auto const encoded = host::encode_bytes<raw::encode_options>(std::array<signed char, 3>{ -1, 0, 1 });
  CHECK(encoded == host::encode_bytes<raw::encode_options>(std::array<unsigned char, 3>{ 255, 0, 1 }));
  CHECK(encoded == host::encode_bytes<raw::encode_options>(std::array<char8_t, 3>{ 255, 0, 1 }));
  CHECK(encoded == host::encode_bytes<raw::encode_options>(bytes{ std::byte{ 255 }, std::byte{}, std::byte{ 1 } }));
  std::string const plain = "one pass over the source";
  constexpr raw::encode_options options{ .block_size_ = 3 };
  std::istringstream input(plain);
  auto source = std::ranges::subrange(std::istreambuf_iterator<char>(input), std::istreambuf_iterator<char>{});
  bytes from_iterator;
  auto const stats = host::checked_stats(host::write_stream(source, std::back_inserter(from_iterator), options));
  CHECK(stats.input_bytes_ == plain.size());
  CHECK(stats.output_bytes_ == from_iterator.size());
  CHECK(from_iterator == host::encode_bytes<raw::encode_options>(plain, options));
  std::ostringstream stream;
  auto const second = host::encode_checked(plain, stream, options);
  auto const output = stream.str();
  CHECK(second.blocks_ == stats.blocks_);
  CHECK(std::ranges::equal(std::as_bytes(std::span(output)), from_iterator));
  CHECK(std::ranges::equal(host::valid_stream<raw::decoder>(from_iterator), std::as_bytes(std::span(plain))));
}

TEST_CASE("Raw DEFLATE checks block sizes before I/O and propagates failures", "[deflate]")
{
  std::string const text = "input";
  auto broken = text | std::views::transform([](char) -> char { throw std::runtime_error("source"); });
  for (auto size : { std::size_t{ 0 }, impl::max_block_size + 1 }) {
    CHECK(host::field_error(host::write_stream(broken, throwing_sink{}, raw::encode_options{ .block_size_ = size }))
          == errc::invalid_argument);
  }
  CHECK_THROWS_AS(host::encode_bytes<raw::encode_options>(broken), std::runtime_error);
  CHECK_THROWS_AS(host::write_stream(text, throwing_sink{}, raw::encode_options{}), std::runtime_error);
}

TEST_CASE("Dynamic DEFLATE package-merge bounds skewed trees and breaks ties by symbol", "[deflate]")
{
  constexpr unsigned data_limit = 15;
  constexpr unsigned header_limit = 7;
  constexpr unsigned symbols = 21;
  std::array<unsigned, symbols> counts{ 1, 1 };
  for (unsigned i = 2; i < symbols; ++i) { counts.at(i) = counts.at(i - 2) + counts.at(i - 1); }
  std::array<unsigned, symbols> widths{};
  REQUIRE(impl::package_merge(counts, data_limit, widths).has_value());
  CHECK(std::ranges::max(widths) == data_limit);
  CHECK(impl::huffman_tree{}.build(impl::alphabet::distance, widths).has_value());
  impl::header_alphabet header{};
  std::ranges::copy(std::span(counts).first(header.size()), header.begin());
  impl::header_alphabet code_lengths{};
  REQUIRE(impl::header_widths(header, code_lengths).has_value());
  CHECK(std::ranges::max(code_lengths) == header_limit);
  CHECK(impl::huffman_tree{}.build(impl::alphabet::code_length, code_lengths).has_value());

  constexpr std::array equal{ 1U, 1U, 0U, 1U };
  std::array<unsigned, equal.size()> equal_result{};
  REQUIRE(impl::package_merge(equal, data_limit, equal_result).has_value());
  CHECK(equal_result == std::array{ 2U, 2U, 0U, 1U });
  CHECK(host::field_error(impl::package_merge(equal, 1, equal_result)) == errc::invalid_argument);

  // Of the two complete depth-three profiles for five symbols, the
  // minimum here uses one bit on the heavy symbol and three on the rest.
  constexpr std::array skew{ 1U, 1U, 2U, 3U, 8U };
  std::array<unsigned, skew.size()> skew_result{};
  REQUIRE(impl::package_merge(skew, 3, skew_result).has_value());
  CHECK(skew_result == std::array{ 3U, 3U, 3U, 3U, 1U });
}

TEST_CASE("Dynamic DEFLATE counts EOB and handles absent and singleton alphabets", "[deflate]")
{
  impl::data_widths empty;
  REQUIRE(impl::token_widths({}, empty).has_value());
  CHECK(empty.literals_.at(impl::end_of_block) == 1);
  CHECK(std::ranges::max(empty.distances_) == 0);
  std::vector<token> const tokens{ { .literal_ = std::byte{} }, { .length_ = 3, .distance_ = 1 } };
  impl::data_widths data;
  REQUIRE(impl::token_widths(tokens, data).has_value());
  CHECK(data.literals_.front() == 2);
  CHECK(data.literals_.at(impl::end_of_block) == 2);
  CHECK(data.literals_.at(impl::lengths.first_symbol_) == 1);
  CHECK(data.distances_.front() == 1);
  for (auto symbol : impl::code_length_order) {
    impl::header_alphabet counts{};
    counts.at(symbol) = 1;
    impl::header_alphabet widths{};
    REQUIRE(impl::header_widths(counts, widths).has_value());
    CHECK(widths.at(symbol) == 1);
    CHECK(std::ranges::count(widths, 1U) == 2);
    CHECK(impl::huffman_tree{}.build(impl::alphabet::code_length, widths).has_value());
  }
}

TEST_CASE("Dynamic DEFLATE greedily partitions zero and nonzero width runs", "[deflate]")
{
  using fields = std::vector<std::array<unsigned, 3>>;
  auto const run = [](unsigned value, std::size_t count) -> fields {
    fields result;
    for (auto item : impl::encode_widths(std::vector<unsigned>(count, value))) {
      result.push_back({ item.symbol_, item.extra_, item.width_ });
    }
    return result;
  };
  constexpr unsigned zero = 0;
  constexpr unsigned literal = 4;
  constexpr unsigned previous = 16;
  constexpr unsigned short_zeros = 17;
  constexpr unsigned long_zeros = 18;
  constexpr unsigned max_short = 10;
  constexpr unsigned min_long = 11;
  constexpr unsigned max_long = 138;
  constexpr unsigned max_extra = 127;
  constexpr unsigned long_bits = 7;
  constexpr unsigned max_previous = 6;
  CHECK(run(zero, 2) == fields{ { 0, 0, 0 }, { 0, 0, 0 } });
  CHECK(run(zero, 3) == fields{ { short_zeros, 0, 3 } });
  CHECK(run(zero, max_short) == fields{ { short_zeros, max_short - 3, 3 } });
  CHECK(run(zero, min_long) == fields{ { long_zeros, 0, long_bits } });
  CHECK(run(zero, max_long) == fields{ { long_zeros, max_extra, long_bits } });
  CHECK(run(zero, max_long + 1) == fields{ { long_zeros, max_extra, long_bits }, { 0, 0, 0 } });
  CHECK(run(zero, max_long + 3) == fields{ { long_zeros, max_extra, long_bits }, { short_zeros, 0, 3 } });
  CHECK(run(literal, 3) == fields{ { literal, 0, 0 }, { literal, 0, 0 }, { literal, 0, 0 } });
  CHECK(run(literal, 4) == fields{ { literal, 0, 0 }, { previous, 0, 2 } });
  CHECK(run(literal, max_previous + 1) == fields{ { literal, 0, 0 }, { previous, 3, 2 } });
  CHECK(run(literal, max_previous + 2) == fields{ { literal, 0, 0 }, { previous, 3, 2 }, { literal, 0, 0 } });
  CHECK(run(literal, max_previous + 4) == fields{ { literal, 0, 0 }, { previous, 3, 2 }, { previous, 0, 2 } });
}

TEST_CASE("Dynamic DEFLATE emits minimal counts for literal-only and singleton distance blocks", "[deflate]")
{
  auto const force = [](std::span<token const> tokens, unsigned extra_literals) -> bytes {
    impl::dynamic_codes codes;
    REQUIRE(codes.build(tokens).has_value());
    bytes result;
    iterator_sink sink(std::back_inserter(result));
    impl::bit_writer output(sink);
    REQUIRE(impl::write_dynamic(output, tokens, codes, true).has_value());
    REQUIRE(output.align().has_value());
    dacoexec::test::deflate_fields input(result);
    constexpr unsigned count_bits = 5;
    constexpr unsigned final_dynamic = 5;
    CHECK(field_value(input.read(3)) == final_dynamic);
    CHECK(field_value(input.read(count_bits)) == extra_literals);
    CHECK(field_value(input.read(count_bits)) == 0);
    CHECK(field_value(input.read(4)) + impl::min_header == codes.header_.header_size_);
    return host::valid_stream<raw::decoder>(result);
  };
  CHECK(force({}, 0).empty());
  std::vector<token> tokens;
  bytes expected;
  for (unsigned i = 0; i < impl::end_of_block; ++i) {
    tokens.push_back({ .literal_ = static_cast<std::byte>(i) });
    expected.push_back(static_cast<std::byte>(i));
  }
  CHECK(force(tokens, 0) == expected);
  tokens.push_back({ .length_ = impl::lengths.maximum_, .distance_ = 1 });
  auto const last = expected.back();
  expected.insert(expected.end(), impl::lengths.maximum_, last);
  CHECK(force(tokens, impl::lengths.symbol_limit() - impl::min_literals) == expected);
}

TEST_CASE("DEFLATE ties prefer fixed then stored then dynamic", "[deflate]")
{
  using impl::block_costs;
  using impl::block_type;
  CHECK(block_costs{ .fixed_ = 1, .stored_ = 1, .dynamic_ = 1 }.cheapest() == block_type::fixed);
  CHECK(block_costs{ .fixed_ = 1, .stored_ = 2, .dynamic_ = 1 }.cheapest() == block_type::fixed);
  CHECK(block_costs{ .fixed_ = 2, .stored_ = 1, .dynamic_ = 1 }.cheapest() == block_type::stored);
  CHECK(block_costs{ .fixed_ = 2, .stored_ = 2, .dynamic_ = 1 }.cheapest() == block_type::dynamic);
}

TEST_CASE("Embedded DEFLATE preserves the next byte", "[deflate]")
{
  constexpr std::byte trailer{ 0xa5 };
  std::string const plain = "abcabcabc";
  auto wire = host::encode_bytes<raw::encode_options>(plain);
  auto const size = wire.size();
  wire.push_back(trailer);
  CHECK(host::stream_error<raw::decoder>(wire) == errc::invalid_payload);
  impl::payload payload;
  constexpr auto window = 256;
  constexpr dacoexec::work_quota quota = 1024;
  payload.reset(plain.size(), { .bytes_ = window });
  impl::unchecked_stream checksum;
  dacoexec::detail::codec::session session;
  session.reset();
  REQUIRE(session.begin(wire.size(), true, quota).has_value());
  bytes output(plain.size());
  dacoexec::detail::codec::step_io pages{ .state_ = session, .input_ = wire, .output_ = output };
  dacoexec::work_quota work = quota;
  auto const status = payload.run(pages, work, checksum);
  REQUIRE(status.value_if());
  CHECK(*status.value_if() == dacoexec::step_status::done);
  CHECK(session.progress_.input_bytes_ == size);
  CHECK(std::ranges::equal(output, std::as_bytes(std::span(plain))));
  REQUIRE(pages.input_.size() == 1);
  CHECK(pages.input_.front() == trailer);
}
