#include "error_test_utils.hpp"
#include "support/archive_cases.hpp"
#include "support/encode_cases.hpp"
#include <array>
#include <catch2/catch_test_macros.hpp>
#include <cstddef>
#include <cstdint>
#include <dacoexec/ans.hpp>
#include <dacoexec/ans_decoder.hpp>
#include <dacoexec/detail/ans/tans/codec.hpp>
#include <dacoexec/detail/ans/tans/inverse.hpp>
#include <dacoexec/detail/ans/tans/table.hpp>
#include <dacoexec/detail/ans/tans/writer.hpp>
#include <dacoexec/detail/io/output_sink.hpp>
#include <dacoexec/detail/model/frequency_model.hpp>
#include <dacoexec/detail/support/endian.hpp>
#include <dacoexec/error.hpp>
#include <iterator>
#include <random>
#include <ranges>
#include <span>
#include <stdexcept>
#include <vector>

// Numeric literals below are wire fixtures, bounds and deliberate corruptions.
// NOLINTBEGIN(cppcoreguidelines-avoid-magic-numbers,readability-magic-numbers)


TEST_CASE("tANS transitions invert every state and present symbol", "[ans][tans]")
{
  namespace ans = dacoexec::detail::ans;
  for (unsigned precision = 8; precision <= 12; ++precision) {
    dacoexec::detail::model::frequency_table counts{};
    for (std::size_t symbol = 0; symbol < counts.size(); ++symbol) { counts.at(symbol) = symbol + 1; }
    auto model = dacoexec::detail::model::make_model(counts, precision);
    ans::tans::tables const table(model);
    ans::tans::transitions transitions;
    REQUIRE(transitions.build({ model.frequencies(), model.cumulative(), precision }, 168).has_value());
    ans::tans::inverse inverse;
    REQUIRE(inverse.build({ model.frequencies(), model.cumulative(), precision }).has_value());
    CHECK(inverse.encode(model.total(), 0).error_if()->field_ == dacoexec::field::entropy_state);
    CHECK(inverse.encode(0, 256).error_if()->field_ == dacoexec::field::normalized_counts);
    for (unsigned symbol = 0; symbol < 256; ++symbol) {
      for (std::uint32_t state = 0; state < model.total(); ++state) {
        auto transition = table.encode(state, symbol);
        auto const checked = inverse.encode(state, symbol);
        if (!checked.has_value() || checked.value_if()->state_ != transition.state_
            || checked.value_if()->num_bits_ != transition.num_bits_ || checked.value_if()->bits_ != transition.bits_) {
          FAIL("Checked inverse differs from prior profile");
        }
        auto entry = transitions.rows_.at(transition.state_);
        if (entry.symbol_ != symbol || entry.num_bits_ != transition.num_bits_
            || entry.baseline_ + transition.bits_ != state) {
          CAPTURE(precision, state, symbol);
          FAIL("tANS transition does not invert decoding");
        }
      }
    }
    SUCCEED("All states and symbols invert decoding at this precision");
  }
}

TEST_CASE("tANS standalone and archive round trips", "[ans][tans]")
{
  namespace ans = dacoexec::detail::ans;
  std::mt19937 random(42);
  for (unsigned precision = 8; precision <= 12; ++precision) {
    for (unsigned distribution = 0; distribution < 4; ++distribution) {
      std::vector<std::byte> input(4096);
      for (auto &value : input) {
        constexpr std::array alphabets{ 1U, 2U, 17U, 256U };
        value = static_cast<std::byte>(random() % alphabets.at(distribution));
      }
      auto model = dacoexec::detail::model::make_model(dacoexec::detail::model::count_frequencies(input), precision);
      auto payload = ans::tans::encode_block(input, model);
      REQUIRE(ans::tans::decode_block(payload, model, input.size()) == input);
      REQUIRE(payload == ans::tans::encode_block(input, model));
      auto truncated = payload;
      truncated.pop_back();
      REQUIRE_THROWS_MATCHES(ans::tans::decode_block(truncated, model, input.size()),
        dacoexec::exception,
        dacoexec::test::error_is(dacoexec::errc::invalid_payload));
      payload.push_back(std::byte{ 0 });
      REQUIRE_THROWS_MATCHES(ans::tans::decode_block(payload, model, input.size()),
        dacoexec::exception,
        dacoexec::test::error_is(dacoexec::errc::invalid_payload));
      auto archive = dacoexec::test::encode_bytes<dacoexec::ans::encode_options>(
        input, { .block_size_ = 1024, .coder_ = dacoexec::ans::entropy_coder::tans, .table_log_ = precision });
      REQUIRE(dacoexec::test::valid_archive<dacoexec::ans::decoder>(archive) == input);
    }
  }
  std::vector<std::byte> empty;
  dacoexec::detail::model::frequency_table counts{};
  counts.at(0) = 1;
  auto byte_model = dacoexec::detail::model::make_model(counts, 10);
  REQUIRE(ans::tans::decode_block(ans::tans::encode_block(empty, byte_model), byte_model, 0).empty());
  REQUIRE(
    dacoexec::test::valid_archive<dacoexec::ans::decoder>(dacoexec::test::encode_bytes<dacoexec::ans::encode_options>(
                                                            empty, { .coder_ = dacoexec::ans::entropy_coder::tans }))
      .empty());
  std::vector<std::byte> target;
  auto const rejected = dacoexec::test::write_stream(empty,
    std::back_inserter(target),
    dacoexec::ans::encode_options{ .coder_ = dacoexec::ans::entropy_coder::tans, .table_log_ = 7 });
  REQUIRE(rejected.error_if());
  CHECK(rejected.error_if()->code_ == dacoexec::errc::invalid_argument);
  CHECK(target.empty());
}

TEST_CASE("tANS canonical payload and malformed state", "[ans][tans]")
{
  namespace ans = dacoexec::detail::ans;
  dacoexec::detail::model::frequency_table counts{};
  counts.at(42) = 1;
  auto model = dacoexec::detail::model::make_model(counts, 10);
  std::vector<std::byte> input(3, std::byte{ 42 });
  auto payload = ans::tans::encode_block(input, model);
  REQUIRE(payload == std::vector<std::byte>(8, std::byte{ 0 }));
  payload.at(1) = std::byte{ 4 };
  REQUIRE_THROWS_MATCHES(ans::tans::decode_block(payload, model, input.size()),
    dacoexec::exception,
    dacoexec::test::error_is(dacoexec::errc::invalid_payload));
  std::vector<std::byte> archive;
  auto const rejected = dacoexec::test::write_stream(input,
    std::back_inserter(archive),
    dacoexec::ans::encode_options{ .coder_ = dacoexec::ans::entropy_coder::tans, .table_log_ = 13 });
  REQUIRE(rejected.error_if());
  CHECK(rejected.error_if()->code_ == dacoexec::errc::invalid_argument);
  REQUIRE(archive.empty());
}

TEST_CASE("tANS frames verify checksum padding and output bounds", "[ans][tans]")
{
  namespace ans = dacoexec::detail::ans;
  std::vector<std::byte> input(4096, std::byte{ 7 });
  input.at(0) = std::byte{ 8 };
  auto model = dacoexec::detail::model::make_model(dacoexec::detail::model::count_frequencies(input), 10);
  auto payload = ans::tans::encode_block(input, model);
  auto bits = dacoexec::detail::support::read_u32_le(std::span<std::byte const>{ payload }.subspan<4, 4>());
  if (bits % 8U != 0) {
    auto damaged = payload;
    damaged.back() |= std::byte{ 1 };
    REQUIRE_THROWS_MATCHES(ans::tans::decode_block(damaged, model, input.size()),
      dacoexec::exception,
      dacoexec::test::error_is(dacoexec::errc::invalid_payload));
  }
  REQUIRE_THROWS_MATCHES(ans::tans::decode_block(payload, model, input.size(), 1),
    dacoexec::exception,
    dacoexec::test::error_is(dacoexec::errc::output_limit_exceeded));
  auto archive = dacoexec::test::encode_bytes<dacoexec::ans::encode_options>(
    input, { .coder_ = dacoexec::ans::entropy_coder::tans });
  REQUIRE(archive.at(dacoexec::detail::codec::native_archive_size) == std::byte{ 2 });
  REQUIRE(dacoexec::test::archive_error<dacoexec::ans::decoder>(archive, { .max_output_bytes_ = 1 })
          == dacoexec::errc::output_limit_exceeded);
  archive.at(dacoexec::detail::codec::native_archive_size + dacoexec::detail::codec::crc_field_offset) ^=
    std::byte{ 1 };
  REQUIRE(dacoexec::test::archive_error<dacoexec::ans::decoder>(archive) == dacoexec::errc::checksum_mismatch);
}

TEST_CASE("tANS two-symbol golden payload", "[ans][tans]")
{
  namespace ans = dacoexec::detail::ans;
  dacoexec::detail::model::frequency_table counts{};
  counts.at(0) = 1;
  counts.at(1) = 1;
  auto model = dacoexec::detail::model::make_model(counts, 8);
  std::vector<std::byte> input{ std::byte{ 0 }, std::byte{ 1 }, std::byte{ 1 }, std::byte{ 0 }, std::byte{ 1 } };
  std::vector<std::byte> golden{ std::byte{ 9 },
    std::byte{ 0 },
    std::byte{ 0 },
    std::byte{ 0 },
    std::byte{ 5 },
    std::byte{ 0 },
    std::byte{ 0 },
    std::byte{ 0 },
    std::byte{ 192 } };
  REQUIRE(ans::tans::encode_block(input, model) == golden);
  REQUIRE(ans::tans::decode_block(golden, model, input.size()) == input);
}

namespace {
// Slow specification packer, retained to detect wire changes in optimized packing.
auto reference_payload(std::span<std::byte const> input, dacoexec::detail::model::frequency_model<256> const &model)
  -> std::vector<std::byte>
{
  namespace ans = dacoexec::detail::ans;
  ans::tans::tables const table(model);
  std::vector<unsigned> bits;
  std::uint32_t state = 0;
  for (auto symbol : std::views::reverse(input)) {
    auto transition = table.encode(state, std::to_integer<unsigned>(symbol));
    for (unsigned bit = 0; bit < transition.num_bits_; ++bit) { bits.push_back((transition.bits_ >> bit) & 1U); }
    state = transition.state_;
  }
  std::vector<std::byte> result;
  for (auto field : { state, static_cast<std::uint32_t>(bits.size()) }) {
    auto bytes = dacoexec::detail::support::write_u32_le(field);
    result.insert(result.end(), bytes.begin(), bytes.end());
  }
  result.resize(8 + ((bits.size() + 7) / 8));
  for (std::size_t bit = 0; bit < bits.size(); ++bit) {
    result.at(8 + (bit / 8)) |= static_cast<std::byte>(bits.at(bits.size() - bit - 1) << (7 - (bit % 8)));
  }
  return result;
}
}// namespace

TEST_CASE("tANS randomized models and packing match the specification", "[ans][tans]")
{
  namespace ans = dacoexec::detail::ans;
  std::mt19937 random(173);
  for (unsigned precision = 8; precision <= 12; ++precision) {
    for (unsigned const alphabet : { 1U, 2U, 17U, 256U }) {
      for (unsigned trial = 0; trial < 3; ++trial) {
        dacoexec::detail::model::frequency_table counts{};
        // Coprime permutation also exercises sparse noncontiguous alphabets.
        for (unsigned symbol = 0; symbol < alphabet; ++symbol) {
          counts.at(((symbol * 73U) + 19U) % 256U) = 1U + (random() % 100000U);
        }
        auto model = dacoexec::detail::model::make_model(counts, precision);
        ans::tans::tables const table(model);
        std::array<unsigned, 256> slots{};
        for (std::uint32_t state = 0; state < model.total(); ++state) { ++slots.at(table.decode(state).symbol_); }
        REQUIRE(slots == model.frequencies());
        for (unsigned symbol = 0; symbol < 256; ++symbol) {
          if (counts.at(symbol) == 0) {
            REQUIRE_THROWS_MATCHES(
              table.encode(0, symbol), dacoexec::exception, dacoexec::test::error_is(dacoexec::errc::invalid_argument));
            continue;
          }
          for (std::uint32_t state = 0; state < model.total(); ++state) {
            auto transition = table.encode(state, symbol);
            auto entry = table.decode(transition.state_);
            if (entry.symbol_ != symbol || entry.num_bits_ != transition.num_bits_
                || entry.baseline_ + transition.bits_ != state) {
              CAPTURE(precision, alphabet, trial, state, symbol);
              FAIL("Randomized tANS transition does not invert decoding");
            }
          }
        }
        for (std::size_t const size : { 0U, 1U, 7U, 8U, 9U, 31U, 257U }) {
          std::vector<std::byte> input(size);
          for (auto &value : input) { value = static_cast<std::byte>((((random() % alphabet) * 73U) + 19U) % 256U); }
          auto payload = ans::tans::encode_block(input, model);
          ans::tans::inverse inverse;
          REQUIRE(inverse.build({ model.frequencies(), model.cumulative(), precision }).has_value());
          std::vector<std::byte> packed_candidate;
          auto const fits = ans::tans::write(input, inverse, packed_candidate, payload.size() + 1);
          REQUIRE(fits.value_if());
          CHECK(*fits.value_if());
          CHECK(packed_candidate == payload);
          auto const tie = ans::tans::write(input, inverse, packed_candidate, payload.size());
          REQUIRE(tie.value_if());
          CHECK_FALSE(*tie.value_if());
          REQUIRE(payload == reference_payload(input, model));
          REQUIRE(ans::tans::decode_block(payload, model, input.size()) == input);
          ans::tans::transitions decode;
          REQUIRE(decode.build({ model.frequencies(), model.cumulative(), precision }, 0).has_value());
          ans::tans::reader decoder;
          auto packed = std::span<std::byte const>(payload);
          REQUIRE(decoder.start(packed.first<8>(), packed.size() - 8, model.total(), 0).has_value());
          packed = packed.subspan(8);
          std::uint64_t offset = 64;
          for (auto value : input) {
            while (decoder.needs_byte(decode)) {
              REQUIRE_FALSE(packed.empty());
              decoder.feed(packed.front());
              packed = packed.subspan(1);
            }
            auto const symbol = decoder.select(decode, offset);
            REQUIRE(symbol.value_if());
            CHECK(*symbol.value_if() == value);
          }
          REQUIRE(decoder.finish(0, offset).has_value());
          CHECK(packed.empty());
          CHECK(offset == 8 * payload.size());
        }
      }
    }
  }
}

TEST_CASE("Unknown ANS coders fail before writing even an empty archive", "[ans][tans]")
{
  std::vector<std::byte> empty;
  std::vector<std::byte> destination;
  // Deliberately exercise an enum value outside the supported enumerators.
  // NOLINTNEXTLINE(clang-analyzer-optin.core.EnumCastOutOfRange)
  auto invalid = static_cast<dacoexec::ans::entropy_coder>(99);
  auto const rejected = dacoexec::test::write_stream(
    empty, std::back_inserter(destination), dacoexec::ans::encode_options{ .coder_ = invalid });
  REQUIRE(rejected.error_if());
  CHECK(rejected.error_if()->code_ == dacoexec::errc::unsupported_coder);
  CHECK(destination.empty());
  REQUIRE_NOTHROW(dacoexec::test::encode_bytes<dacoexec::ans::encode_options>(empty, { .table_log_ = 0 }));
}

TEST_CASE("One DAN1 archive mixes RAW rANS and tANS", "[ans][tans]")
{
  namespace ans = dacoexec::detail::ans;
  std::vector<std::byte> archive;
  std::vector<std::byte> expected;
  for (auto coder : { ans::entropy_coder::rans, ans::entropy_coder::rans, ans::entropy_coder::tans }) {
    bool const raw = expected.empty();
    std::vector<std::byte> input(raw ? 1 : 4096, std::byte{ 42 });
    auto const wire = dacoexec::test::encode_bytes<dacoexec::ans::encode_options>(input, { .coder_ = coder });
    CHECK(wire.at(8) == static_cast<std::byte>(raw ? 0 : (coder == ans::entropy_coder::rans ? 1 : 2)));
    if (!archive.empty()) { archive.resize(archive.size() - 13); }
    archive.insert(archive.end(), wire.begin() + (archive.empty() ? 0 : 8), wire.end());
    expected.insert(expected.end(), input.begin(), input.end());
  }
  REQUIRE(dacoexec::test::valid_archive<dacoexec::ans::decoder>(archive) == expected);
  archive.push_back(std::byte{ 0 });
  REQUIRE(dacoexec::test::archive_error<dacoexec::ans::decoder>(archive) == dacoexec::errc::invalid_archive);
}

TEST_CASE("tANS archive metadata rejects invalid precision counts and frequencies", "[ans][tans]")
{
  namespace ans = dacoexec::detail::ans;
  std::vector<std::byte> input(4096, std::byte{ 42 });
  auto archive = dacoexec::test::encode_bytes<dacoexec::ans::encode_options>(
    input, { .coder_ = dacoexec::ans::entropy_coder::tans });
  auto const model_offset = dacoexec::detail::codec::native_archive_size + dacoexec::detail::codec::frame_header_size;
  for (auto offset : { model_offset, model_offset + 1, model_offset + 4 }) {
    auto damaged = archive;
    damaged.at(offset) = std::byte{ 0 };
    REQUIRE(dacoexec::test::archive_error<dacoexec::ans::decoder>(damaged) == dacoexec::errc::invalid_frame);
  }
  auto damaged = archive;
  damaged.resize(damaged.size() - 1);
  REQUIRE(dacoexec::test::archive_error<dacoexec::ans::decoder>(damaged) == dacoexec::errc::truncated_archive);
}

TEST_CASE("tANS skewed golden vectors retain the original wire format", "[ans][tans]")
{
  namespace ans = dacoexec::detail::ans;
  dacoexec::detail::model::frequency_table counts{};
  counts.at(0) = 1;
  counts.at(1) = 3;
  counts.at(2) = 5;
  counts.at(3) = 9;
  std::vector<std::byte> input;
  for (unsigned symbol : { 3U, 3U, 0U, 1U, 2U, 3U, 0U, 2U, 3U }) { input.push_back(static_cast<std::byte>(symbol)); }
  constexpr std::array logs{ 8U, 10U, 12U };
  constexpr std::array<std::array<unsigned, 11>, 3> vectors{ { { 89, 0, 0, 0, 18, 0, 0, 0, 229, 237, 128 },
    { 7, 2, 0, 0, 18, 0, 0, 0, 229, 203, 128 },
    { 103, 8, 0, 0, 18, 0, 0, 0, 131, 241, 128 } } };
  for (std::size_t index = 0; index < logs.size(); ++index) {
    auto model = dacoexec::detail::model::make_model(counts, logs.at(index));
    std::vector<std::byte> golden;
    for (auto value : vectors.at(index)) { golden.push_back(static_cast<std::byte>(value)); }
    REQUIRE(ans::tans::encode_block(input, model) == golden);
    REQUIRE(ans::tans::decode_block(golden, model, input.size()) == input);
  }
}

TEST_CASE("tANS rejects nonterminal states and excess valid bits", "[ans][tans]")
{
  namespace ans = dacoexec::detail::ans;
  dacoexec::detail::model::frequency_table counts{};
  counts.at(0) = 1;
  counts.at(1) = 1;
  auto model = dacoexec::detail::model::make_model(counts, 8);
  std::vector<std::byte> input{ std::byte{ 0 }, std::byte{ 1 } };
  auto payload = ans::tans::encode_block(input, model);
  auto damaged = payload;
  damaged.at(4) = std::byte{ 3 };// Extra valid bit, still within the same final byte.
  REQUIRE_THROWS_MATCHES(ans::tans::decode_block(damaged, model, 2),
    dacoexec::exception,
    dacoexec::test::error_is(dacoexec::errc::invalid_payload));
  damaged = payload;
  damaged.at(4) = std::byte{ 1 };
  REQUIRE_THROWS_MATCHES(ans::tans::decode_block(damaged, model, 2),
    dacoexec::exception,
    dacoexec::test::error_is(dacoexec::errc::invalid_payload));
  std::vector<std::byte> nonterminal(8, std::byte{ 0 });
  nonterminal.at(0) = std::byte{ 1 };
  REQUIRE_THROWS_MATCHES(ans::tans::decode_block(nonterminal, model, 0),
    dacoexec::exception,
    dacoexec::test::error_is(dacoexec::errc::invalid_payload));
}

// NOLINTEND(cppcoreguidelines-avoid-magic-numbers,readability-magic-numbers)
