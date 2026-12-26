#include "error_test_utils.hpp"
#include "support/archive_cases.hpp"
#include "support/archive_schedules.hpp"
#include "support/encode_cases.hpp"
#include <catch2/catch_test_macros.hpp>
#include <dacoexec/ans.hpp>
#include <dacoexec/ans_decoder.hpp>
#include <dacoexec/detail/ans/input_frame.hpp>
#include <dacoexec/detail/ans/metadata.hpp>
#include <dacoexec/detail/ans/parallel_decoder.hpp>
#include <dacoexec/detail/ans/payload.hpp>
#include <dacoexec/detail/ans/rans/codec.hpp>
#include <dacoexec/detail/codec/checked_encode_source.hpp>
#include <dacoexec/detail/io/output_sink.hpp>
#include <dacoexec/detail/model/frequency_model.hpp>
#include <dacoexec/detail/support/byte.hpp>
#include <dacoexec/detail/support/crc32.hpp>
#include <dacoexec/detail/support/endian.hpp>
#include <dacoexec/detail/views/blocks.hpp>
#include <dacoexec/error.hpp>

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <forward_list>
#include <initializer_list>
#include <ios>
#include <iterator>
#include <limits>
#include <list>
#include <random>
#include <ranges>
#include <span>
#include <sstream>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

namespace {
namespace ans = dacoexec::detail::ans;
using bytes = std::vector<std::byte>;
constexpr std::size_t block_size = 4096;
constexpr unsigned seed = 1729;

auto archive(bytes const &input) -> bytes
{
  bytes output;
  dacoexec::detail::io::iterator_sink sink{ std::back_inserter(output) };
  auto const stats =
    dacoexec::test::encode_checked(input, sink, dacoexec::ans::encode_options{ .block_size_ = block_size });
  REQUIRE(stats.input_bytes_ == input.size());
  REQUIRE(stats.output_bytes_ == output.size());
  return output;
}

auto restore(bytes const &input, std::uint64_t limit = std::numeric_limits<std::uint64_t>::max()) -> bytes
{
  bytes output;
  dacoexec::detail::io::iterator_sink sink{ std::back_inserter(output) };
  auto const stats = dacoexec::test::checked_stats(
    dacoexec::test::read_archive<dacoexec::ans::decoder>(input, sink, { block_size, limit }));
  REQUIRE(stats.input_bytes_ == input.size());
  REQUIRE(stats.output_bytes_ == output.size());
  return output;
}
}// namespace

TEST_CASE("rANS has a stable wire vector and rejects symbols absent from its model", "[ans]")
{
  dacoexec::detail::model::frequency_table counts{};
  counts.at(0) = 1;
  counts.at(1) = 1;
  auto const model = dacoexec::detail::model::make_model(counts, 1);
  bytes input{ std::byte{ 0 }, std::byte{ 1 }, std::byte{ 0 }, std::byte{ 1 } };
  bytes const expected{ std::byte{ 0x0a }, std::byte{ 0 }, std::byte{ 0 }, std::byte{ 0x08 } };
  auto const encoded = ans::rans::encode_block(input, model);
  REQUIRE(encoded == expected);
  REQUIRE(ans::rans::decode_block(encoded, model, input.size()) == input);
  bytes const invalid{ std::byte{ 0 }, std::byte{ 2 } };
  REQUIRE_THROWS_MATCHES(ans::rans::encode_block(invalid, model),
    dacoexec::exception,
    dacoexec::test::error_is(dacoexec::errc::invalid_argument));
  counts.at(1) = 0;
  auto const single = dacoexec::detail::model::make_model(counts);
  REQUIRE_THROWS_MATCHES(ans::rans::encode_block(input, single),
    dacoexec::exception,
    dacoexec::test::error_is(dacoexec::errc::invalid_argument));
  bytes repeated(block_size, std::byte{ 0 });
  auto const compact = ans::rans::encode_block(repeated, single);
  REQUIRE(compact.size() == sizeof(std::uint32_t));
  REQUIRE(ans::rans::decode_block(compact, single, repeated.size()) == repeated);
}

TEST_CASE("rANS round trips byte alphabets at every supported precision", "[ans]")
{
  std::mt19937 random{ seed };
  bytes input(block_size);
  std::ranges::generate(input, [&random]() -> std::byte { return static_cast<std::byte>(random()); });
  for (unsigned precision = dacoexec::detail::support::bits_per_byte;
    precision <= dacoexec::detail::model::max_precision_bits;
    ++precision) {
    auto const model =
      dacoexec::detail::model::make_model(dacoexec::detail::model::count_frequencies(input), precision);
    auto const encoded = ans::rans::encode_block(input, model);
    REQUIRE(ans::rans::decode_block(encoded, model, input.size()) == input);
    REQUIRE_THROWS_MATCHES(ans::rans::decode_block(encoded, model, input.size(), input.size() - 1),
      dacoexec::exception,
      dacoexec::test::error_is(dacoexec::errc::output_limit_exceeded));
    for (std::size_t size = 0; size < encoded.size(); ++size) {
      REQUIRE_THROWS_MATCHES(ans::rans::decode_block(std::span(encoded).first(size), model, input.size()),
        dacoexec::exception,
        dacoexec::test::error_is(dacoexec::errc::invalid_payload));
    }
    auto trailing = encoded;
    trailing.push_back(std::byte{ 0 });
    REQUIRE_THROWS_MATCHES(ans::rans::decode_block(trailing, model, input.size()),
      dacoexec::exception,
      dacoexec::test::error_is(dacoexec::errc::invalid_payload));
  }
}

TEST_CASE("ANS blocks choose RAW based on complete model cost", "[ans]")
{
  bytes repeated(block_size, std::byte{ 'A' });
  ans::packed_candidate candidate;
  REQUIRE(*candidate.build(repeated).value_if() == ans::native_kind::compressed);
  bytes tiny{ std::byte{ 'A' } };
  REQUIRE(*candidate.build(tiny).value_if() == ans::native_kind::raw);
  CHECK(candidate.metadata().empty());
  CHECK(candidate.payload_.empty());
}

TEST_CASE("DAN1 validates framing, checksums, models and output limits", "[ans]")
{
  bytes input(block_size + 1, std::byte{ 'A' });
  auto const encoded = archive(input);
  REQUIRE(restore(encoded) == input);
  REQUIRE(restore(archive({})).empty());
  REQUIRE(dacoexec::test::archive_error<dacoexec::ans::decoder>(encoded, { .max_output_bytes_ = input.size() - 1 })
          == dacoexec::errc::output_limit_exceeded);
  auto trailing = encoded;
  trailing.push_back(std::byte{ 0 });
  REQUIRE(dacoexec::test::archive_error<dacoexec::ans::decoder>(trailing) == dacoexec::errc::invalid_archive);
  for (std::size_t size = 0; size < encoded.size(); ++size) {
    REQUIRE(dacoexec::test::archive_error<dacoexec::ans::decoder>(
              bytes(encoded.begin(), encoded.begin() + static_cast<std::ptrdiff_t>(size)))
            == dacoexec::errc::truncated_archive);
  }
  auto corrupt = encoded;
  corrupt.at(dacoexec::detail::codec::native_archive_size + dacoexec::detail::codec::crc_field_offset) ^=
    std::byte{ 1 };
  REQUIRE(dacoexec::test::archive_error<dacoexec::ans::decoder>(corrupt) == dacoexec::errc::checksum_mismatch);
  corrupt = encoded;
  corrupt.at(dacoexec::detail::codec::native_archive_size + dacoexec::detail::codec::frame_header_size) =
    std::byte{ 0 };
  REQUIRE(dacoexec::test::archive_error<dacoexec::ans::decoder>(corrupt) == dacoexec::errc::invalid_frame);
  corrupt = encoded;
  auto const first_frequency = dacoexec::detail::codec::native_archive_size + dacoexec::detail::codec::frame_header_size
                               + ans::metadata_prefix_size + sizeof(std::uint8_t);
  corrupt.at(first_frequency) = std::byte{ 1 };
  REQUIRE(dacoexec::test::archive_error<dacoexec::ans::decoder>(corrupt) == dacoexec::errc::invalid_frame);
}

TEST_CASE("rANS rejects invalid decoder states", "[ans]")
{
  dacoexec::detail::model::frequency_table counts{};
  counts.at(0) = 1;
  counts.at(1) = 1;
  auto const model = dacoexec::detail::model::make_model(counts);
  bytes const empty;
  auto const encoded_empty = ans::rans::encode_block(empty, model);
  REQUIRE(ans::rans::decode_block(encoded_empty, model, 0).empty());
  bytes invalid_state(sizeof(std::uint32_t), std::byte{ 0 });
  REQUIRE_THROWS_MATCHES(ans::rans::decode_block(invalid_state, model, 0),
    dacoexec::exception,
    dacoexec::test::error_is(dacoexec::errc::invalid_payload));
  constexpr auto all_bits_set = std::numeric_limits<unsigned char>::max();
  invalid_state.assign(sizeof(std::uint32_t), static_cast<std::byte>(all_bits_set));
  REQUIRE_THROWS_MATCHES(ans::rans::decode_block(invalid_state, model, 0),
    dacoexec::exception,
    dacoexec::test::error_is(dacoexec::errc::invalid_payload));
  auto wrong_terminal = encoded_empty;
  wrong_terminal.front() ^= std::byte{ 1 };
  REQUIRE_THROWS_MATCHES(ans::rans::decode_block(wrong_terminal, model, 0),
    dacoexec::exception,
    dacoexec::test::error_is(dacoexec::errc::invalid_payload));
}

TEST_CASE("DAN1 sparse model cost includes only present symbols", "[ans]")
{
  constexpr std::size_t single_symbol_model_size = 6;
  constexpr std::size_t dense_model_size = 771;
  auto const single =
    dacoexec::detail::model::make_model(dacoexec::detail::model::count_frequencies(bytes{ std::byte{ 'A' } }));
  REQUIRE(ans::metadata_size(single) == single_symbol_model_size);
  dacoexec::detail::model::frequency_table counts{};
  counts.fill(1);
  REQUIRE(ans::metadata_size(dacoexec::detail::model::make_model(counts)) == dense_model_size);
  bytes input(block_size, std::byte{ 'A' });
  auto const encoded = archive(input);
  REQUIRE(encoded.size()
          == dacoexec::detail::codec::native_archive_size + (2 * dacoexec::detail::codec::frame_header_size)
               + single_symbol_model_size + sizeof(std::uint32_t));
  auto corrupt = encoded;
  auto const model_offset = dacoexec::detail::codec::native_archive_size + dacoexec::detail::codec::frame_header_size;
  auto const entry_count_offset = model_offset + sizeof(std::uint8_t);
  corrupt.at(entry_count_offset) = std::byte{ 0 };
  REQUIRE(dacoexec::test::archive_error<dacoexec::ans::decoder>(corrupt) == dacoexec::errc::invalid_frame);
  auto maximum_archive = encoded;
  maximum_archive.at(model_offset) = std::byte{ 16 };
  maximum_archive.at(model_offset + 4) = std::byte{ 255 };
  maximum_archive.at(model_offset + 5) = std::byte{ 255 };
  REQUIRE(restore(maximum_archive) == input);
}

TEST_CASE("DAN1 sparse models require unique sorted symbols", "[ans]")
{
  bytes input(block_size, std::byte{ 'A' });
  input.back() = std::byte{ 'B' };
  auto const encoded = archive(input);
  REQUIRE(restore(encoded) == input);
  auto const model_offset = dacoexec::detail::codec::native_archive_size + dacoexec::detail::codec::frame_header_size;
  auto const first_symbol_offset = model_offset + ans::metadata_prefix_size;
  auto const second_symbol_offset = first_symbol_offset + ans::metadata_entry_size;
  auto duplicate = encoded;
  duplicate.at(second_symbol_offset) = duplicate.at(first_symbol_offset);
  REQUIRE(dacoexec::test::archive_error<dacoexec::ans::decoder>(duplicate) == dacoexec::errc::invalid_frame);
  auto unordered = encoded;
  std::swap(unordered.at(first_symbol_offset), unordered.at(second_symbol_offset));
  REQUIRE(dacoexec::test::archive_error<dacoexec::ans::decoder>(unordered) == dacoexec::errc::invalid_frame);
  auto oversized = encoded;
  auto const count_offset = model_offset + sizeof(std::uint8_t);
  auto const invalid_count =
    dacoexec::detail::support::write_u16_le(static_cast<std::uint16_t>(dacoexec::detail::model::alphabet_size + 1));
  std::ranges::copy(invalid_count, oversized.begin() + static_cast<std::ptrdiff_t>(count_offset));
  REQUIRE(dacoexec::test::archive_error<dacoexec::ans::decoder>(oversized) == dacoexec::errc::invalid_frame);
}

namespace {
auto wire_bytes(std::initializer_list<unsigned char> values) -> bytes
{
  bytes result;
  std::ranges::transform(
    values, std::back_inserter(result), [](unsigned char value) -> std::byte { return static_cast<std::byte>(value); });
  return result;
}
}// namespace

TEST_CASE("DAN1 serialization matches golden wire vectors", "[ans][wire]")
{
  auto const empty_wire = wire_bytes({ 0x44,
    0x41,
    0x4e,
    0x31,
    0x00,
    0x00,
    0x00,
    0x00,
    0xff,
    0x00,
    0x00,
    0x00,
    0x00,
    0x00,
    0x00,
    0x00,
    0x00,
    0x00,
    0x00,
    0x00,
    0x00 });
  auto const raw_wire = wire_bytes({ 0x44,
    0x41,
    0x4e,
    0x31,
    0x00,
    0x00,
    0x00,
    0x00,
    0x00,
    0x01,
    0x00,
    0x00,
    0x00,
    0x01,
    0x00,
    0x00,
    0x00,
    0x8b,
    0x9e,
    0xd9,
    0xd3,
    0x41,
    0xff,
    0x00,
    0x00,
    0x00,
    0x00,
    0x00,
    0x00,
    0x00,
    0x00,
    0x00,
    0x00,
    0x00,
    0x00 });
  auto const repeated_wire = wire_bytes({ 0x44,
    0x41,
    0x4e,
    0x31,
    0x00,
    0x00,
    0x00,
    0x00,
    0x01,
    0x00,
    0x10,
    0x00,
    0x00,
    0x04,
    0x00,
    0x00,
    0x00,
    0x40,
    0x34,
    0xa6,
    0xfe,
    0x0c,
    0x01,
    0x00,
    0x41,
    0xff,
    0x0f,
    0x00,
    0x00,
    0x80,
    0x00,
    0xff,
    0x00,
    0x00,
    0x00,
    0x00,
    0x00,
    0x00,
    0x00,
    0x00,
    0x00,
    0x00,
    0x00,
    0x00 });
  auto const two_symbol_wire = wire_bytes({ 0x44,
    0x41,
    0x4e,
    0x31,
    0x00,
    0x00,
    0x00,
    0x00,
    0x01,
    0x03,
    0x00,
    0x00,
    0x00,
    0x04,
    0x00,
    0x00,
    0x00,
    0x64,
    0x62,
    0x8d,
    0x4d,
    0x01,
    0x02,
    0x00,
    0x41,
    0x00,
    0x00,
    0x42,
    0x00,
    0x00,
    0x02,
    0x00,
    0x00,
    0x04,
    0xff,
    0x00,
    0x00,
    0x00,
    0x00,
    0x00,
    0x00,
    0x00,
    0x00,
    0x00,
    0x00,
    0x00,
    0x00 });
  REQUIRE(archive({}) == empty_wire);
  REQUIRE(archive(bytes{ std::byte{ 'A' } }) == raw_wire);
  REQUIRE(archive(bytes(block_size, std::byte{ 'A' })) == repeated_wire);
  REQUIRE(restore(empty_wire).empty());
  REQUIRE(restore(raw_wire) == bytes{ std::byte{ 'A' } });
  REQUIRE(restore(repeated_wire) == bytes(block_size, std::byte{ 'A' }));

  bytes const input{ std::byte{ 'A' }, std::byte{ 'B' }, std::byte{ 'A' } };
  dacoexec::detail::model::frequency_table counts{};
  counts.at('A') = 1;
  counts.at('B') = 1;
  auto const model = dacoexec::detail::model::make_model(counts, 1);
  auto const payload = ans::rans::encode_block(input, model);
  REQUIRE(std::ranges::equal(payload, std::span(two_symbol_wire).subspan(30, payload.size())));
  REQUIRE(restore(two_symbol_wire) == input);
}

TEST_CASE("rANS produces identical payloads across range categories", "[ans][ranges]")
{
  bytes input(block_size);
  for (std::size_t index = 0; index < input.size(); ++index) {
    input.at(index) = static_cast<std::byte>(index % dacoexec::detail::model::alphabet_size);
  }
  auto const model = dacoexec::detail::model::make_model(dacoexec::detail::model::count_frequencies(input));
  auto const expected = ans::rans::encode_block(input, model);
  std::list<std::byte> linked(input.begin(), input.end());
  REQUIRE(ans::rans::encode_block(linked, model) == expected);
  auto noncommon = std::ranges::subrange(
    std::counted_iterator(linked.begin(), static_cast<std::ptrdiff_t>(linked.size())), std::default_sentinel);
  REQUIRE(ans::rans::encode_block(noncommon, model) == expected);
  std::forward_list<std::byte> const forward(input.begin(), input.end());
  REQUIRE(ans::rans::encode_block(forward, model) == expected);
  std::string text;
  std::ranges::transform(input, std::back_inserter(text), [](std::byte byte) -> char {
    return static_cast<char>(std::to_integer<unsigned char>(byte));
  });
  std::istringstream stream{ text };
  auto single_pass = std::ranges::istream_view<char>(stream >> std::noskipws);
  REQUIRE(ans::rans::encode_block(single_pass, model) == expected);
  REQUIRE(ans::rans::decode_block(expected, model, input.size()) == input);
}

TEST_CASE("DAN1 writes sparse metadata in one sink call", "[ans][wire]")
{
  struct recording_sink
  {
    std::vector<std::size_t> sizes_;

    auto write(std::span<std::byte const> data) -> void { sizes_.push_back(data.size()); }
  } sink;

  bytes const plain(block_size, std::byte{ 'A' });
  REQUIRE(dacoexec::test::write_stream(plain, sink, dacoexec::ans::encode_options{}).has_value());
  REQUIRE(sink.sizes_ == std::vector<std::size_t>{ 8, 13, 6, 4, 13 });
}

TEST_CASE("DAN1 mixed profiles dispatch and verify independently at every split", "[ans][wire]")
{
  namespace api = dacoexec::ans;
  using coder = api::entropy_coder;
  using reader = dacoexec::ans::decoder;
  std::vector<std::byte> expected;
  auto wire = dacoexec::test::encode_bytes<api::encode_options>(std::vector<std::byte>{});
  auto const append = [&](coder selected, unsigned log, std::size_t size, unsigned tag) {
    std::vector<std::byte> plain(size);
    for (std::size_t i = 0; i < plain.size(); ++i) { plain.at(i) = static_cast<std::byte>(i % 7); }
    auto const next =
      dacoexec::test::encode_bytes<api::encode_options>(plain, { .coder_ = selected, .table_log_ = log });
    REQUIRE(next.at(8) == static_cast<std::byte>(tag));
    wire.resize(wire.size() - 13);
    wire.insert(wire.end(), next.begin() + 8, next.end());
    expected.insert(expected.end(), plain.begin(), plain.end());
  };
  append(coder::rans, 0, 131, 1);
  append(coder::tans, 8, 154, 2);
  append(coder::tans, 9, 1, 0);
  append(coder::rans4, 0, 201, 3);
  append(coder::tans, 12, 409, 2);
  for (std::size_t split = 0; split <= wire.size(); ++split) {
    REQUIRE(dacoexec::test::compare_archive_schedules<reader>(wire, 17, split, expected.size()));
  }
  reader decoder;
  std::vector<std::byte> scratch(expected.size(), std::byte{ 0xff });
  std::vector<std::byte> output(expected.size());
  REQUIRE(decoder.reset({ expected.size(), expected.size() }, scratch).has_value());
  auto const status = decoder.step(wire, true, output, 100000);
  REQUIRE(status.value_if());
  CHECK(*status.value_if() == dacoexec::step_status::done);
  CHECK(output == expected);
  CHECK(decoder.progress().frames_ == 5);
}

TEST_CASE("DAN1 ordered workers preflight entropy headers before allocating plaintext", "[ans][wire]")
{
  namespace impl = dacoexec::detail::ans;
  using coder = dacoexec::ans::entropy_coder;

  struct destination
  {
    std::vector<std::byte> bytes_;

    void write(std::span<std::byte const> &page) { bytes_.insert(bytes_.end(), page.begin(), page.end()); }
  };

  for (auto selected : { coder::rans, coder::rans4, coder::tans }) {
    std::vector<std::byte> const plain(1024, std::byte{ 1 });
    auto archive = dacoexec::test::encode_bytes<dacoexec::ans::encode_options>(plain, { .coder_ = selected });
    for (auto offset : { 0U, 21U, 30U }) {
      auto damaged = archive;
      if (offset != 0) { damaged.at(offset) = std::byte{ 255 }; }
      auto wire = std::span<std::byte const>(damaged);
      destination output;
      impl::batch_source<decltype(wire), destination> source{ wire, &output, {} };
      source.initialize();
      while (auto frame = source.next()) {
        auto block = impl::batch_worker{}(std::move(*frame));
        if (offset == 0) {
          REQUIRE_FALSE(block.diagnostic_);
          source.commit(std::move(block));
        } else {
          CHECK(block.bytes_.empty());
          CHECK(block.diagnostic_
                == dacoexec::failure{ dacoexec::errc::invalid_payload, dacoexec::field::entropy_state, 216 });
        }
      }
      if (offset == 21) {
        CHECK(source.diagnostic_
              == dacoexec::failure{ dacoexec::errc::invalid_frame, dacoexec::field::normalized_counts, 168 });
      } else {
        CHECK_FALSE(source.diagnostic_);
      }
      CHECK(output.bytes_ == (offset == 0 ? plain : std::vector<std::byte>{}));
    }
  }
}

TEST_CASE("DAN1 capped candidates reproduce complete legacy frame bytes", "[ans][compatibility]")
{
  using coder = dacoexec::ans::entropy_coder;

  // CRCs over concatenated legacy archives for each profile and alphabet, captured before cutover.
  constexpr std::array expected{
    2721708694U,
    3832177758U,
    2971151655U,
    2183330997U,
    2531954898U,
    3710673107U,
    3326737182U,
    1906301581U,
    1458687408U,
    2963381665U,
    3161743578U,
    3795824325U,
    2241330039U,
    3130269881U,
    2916801410U,
    3336815118U,
    4159928970U,
    3138436029U,
    3220510866U,
    1299458046U,
    1010298862U,
    2332704700U,
    1103337691U,
    252138148U,
    1081180573U,
    600979448U,
    99174508U,
    1304500592U,
  };
  std::size_t next = 0;
  std::mt19937 random{ 69 };
  for (unsigned index = 0; index < 7; ++index) {
    auto const selected = index == 0 ? coder::rans : index == 1 ? coder::rans4 : coder::tans;

    for (auto alphabet : { 1U, 3U, 17U, 256U }) {
      std::vector<std::byte> combined;
      for (auto size : { 1U, 4U, 5U, 7U, 8U, 9U, 10U, 11U, 12U, 14U, 15U, 16U, 22U, 23U, 256U, 4096U, 33000U }) {
        CAPTURE(selected, alphabet, size);
        std::vector<std::byte> source(size);
        for (auto &value : source) { value = static_cast<std::byte>(random() % alphabet); }
        dacoexec::detail::ans::packed_candidate candidate;
        candidate.coder_ = selected;
        candidate.table_log_ = 6U + index;
        auto const chosen = candidate.build(source);
        REQUIRE(chosen.value_if());
        auto const archive = dacoexec::test::encode_bytes<dacoexec::ans::encode_options>(
          source, { .coder_ = selected, .table_log_ = 6U + index });
        REQUIRE(archive.at(8) == static_cast<std::byte>(*chosen.value_if()));
        if (*chosen.value_if() != dacoexec::detail::codec::native_kind::raw) {
          auto const body = std::span(archive).subspan(21, archive.size() - 34);
          CHECK(std::ranges::equal(body.first(candidate.metadata().size()), candidate.metadata()));
          CHECK(std::ranges::equal(body.subspan(candidate.metadata().size()), candidate.payload_));
        }
        combined.insert(combined.end(), archive.begin(), archive.end());
      }
      CHECK(dacoexec::detail::support::crc32(combined) == expected.at(next++));
    }
  }
}

TEST_CASE("DAN1 staged writes and workers share profile checks before the header", "[ans][compatibility]")
{
  namespace impl = dacoexec::detail::ans;
  namespace codec = dacoexec::detail::codec;
  using coder = dacoexec::ans::entropy_coder;

  struct options
  {
    std::size_t block_size_ = 1024;
    coder coder_ = coder::rans;
    unsigned table_log_ = 10;
    std::uint64_t max_input_bytes_ = 4096;
    std::uint64_t max_output_bytes_ = 8192;
  };

  struct sink
  {
    std::vector<std::byte> bytes_;

    void write(std::span<std::byte const> page) { bytes_.insert(bytes_.end(), page.begin(), page.end()); }
  };

  std::vector<std::byte> const plain(2200);
  for (options opts : { options{ .coder_ = coder::rans },
         options{ .coder_ = coder::rans4 },
         options{ .coder_ = coder::tans },
         options{ .coder_ = coder::tans, .table_log_ = 7 },
         options{ .coder_ = static_cast<coder>(255) } }) {
    auto const selected = opts.coder_;
    auto page = std::span(plain);
    auto read = [&](std::span<std::byte> target) -> dacoexec::read_result {
      auto const part = page.first(std::min(page.size(), std::min(target.size(), std::size_t{ 19 })));
      std::ranges::copy(part, target.begin());
      page = page.subspan(part.size());
      return { .count_ = part.size(), .final_ = part.empty() };
    };
    sink direct;
    auto write = [&](std::span<std::byte const> part) -> dacoexec::write_result {
      direct.write(part);
      return { .accepted_ = part.size() };
    };
    auto const encoded = codec::encode_archive<impl::packed_candidate, impl::signature>(read, write, opts, {});
    sink batch;
    codec::checked_encode_source<decltype(page), sink, impl::packed_candidate, impl::signature, options> source{
      std::span(plain), &batch, opts
    };
    source.initialize();
    if (selected > coder::rans4 || opts.table_log_ < 8) {
      REQUIRE(source.diagnostic_);
      REQUIRE(encoded.error_if());
      CHECK(*source.diagnostic_ == *encoded.error_if());
      CHECK(source.diagnostic_->code_
            == (selected > coder::rans4 ? dacoexec::errc::unsupported_coder : dacoexec::errc::invalid_argument));
      CHECK(page.size() == plain.size());
      CHECK(batch.bytes_.empty());
      CHECK(direct.bytes_.empty());
      continue;
    }
    REQUIRE(encoded.has_value());
    REQUIRE_FALSE(source.diagnostic_);
    while (auto block = source.next()) {
      auto staged = codec::prepare_frame<impl::packed_candidate, options>{ opts }(std::move(*block));
      REQUIRE_FALSE(staged.diagnostic_);
      source.commit(std::move(staged));
    }
    auto const stats = source.finish();
    REQUIRE_FALSE(source.diagnostic_);
    CHECK(stats.frames_ == 3);
    CHECK(batch.bytes_ == direct.bytes_);
    CHECK(batch.bytes_
          == dacoexec::test::encode_bytes<dacoexec::ans::encode_options>(
            plain, { .block_size_ = opts.block_size_, .coder_ = selected }));
  }
}
