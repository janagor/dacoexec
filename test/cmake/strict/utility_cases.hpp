#ifndef DACOEXEC_TEST_UTILITY_CASES_HPP
#define DACOEXEC_TEST_UTILITY_CASES_HPP
#include <array>
#include <cstddef>
#include <cstdint>
#include <dacoexec/bit.hpp>
#include <dacoexec/bwt.hpp>
#include <dacoexec/integer.hpp>
#include <dacoexec/mtf.hpp>
#include <dacoexec/numeric.hpp>
#include <dacoexec/packing.hpp>
#include <dacoexec/result.hpp>
#include <dacoexec/timeseries.hpp>
#include <span>

namespace dacoexec::test {
// NOLINTBEGIN(cppcoreguidelines-avoid-magic-numbers,readability-magic-numbers) Exact wire fields and mutation exit
// codes.
inline auto bwt_checks() noexcept -> bool
{
  constexpr std::array column{ std::byte{ 1 }, std::byte{} };
  std::array<std::byte, 2> plain{};
  std::array<std::byte, bwt::workspace_size(column.size())> scratch{};
  auto const invalid = bwt::inverse(column, 2, plain, scratch);
  auto const small = bwt::inverse(column, 1, plain, std::span(scratch).subspan(1));
  return invalid.error_if() != nullptr && *invalid.error_if() == failure{ errc::invalid_argument, field::primary_row }
         && small.error_if() != nullptr && *small.error_if() == failure{ errc::capacity_exceeded, field::workspace }
         && bwt::inverse(column, 1, plain, scratch).has_value() && plain == column;
}

inline auto mtf_checks() noexcept -> bool
{
  std::array ranks{ std::byte{ 2 }, std::byte{}, std::byte{ 2 }, std::byte{ 1 } };
  auto const small = mtf::decode(ranks, std::span(ranks).first(3));
  return small.error_if() != nullptr && *small.error_if() == failure{ errc::capacity_exceeded, field::output }
         && mtf::decode(ranks, ranks).has_value()
         && ranks == std::array{ std::byte{ 2 }, std::byte{ 2 }, std::byte{ 1 }, std::byte{ 2 } };
}

inline auto mtf_forward_checks() noexcept -> bool
{
  std::array input{ std::byte{ 2 }, std::byte{ 2 }, std::byte{ 1 }, std::byte{ 2 } };
  return mtf::encode(input, input).has_value()
         && input == std::array{ std::byte{ 2 }, std::byte{}, std::byte{ 2 }, std::byte{ 1 } };
}

inline auto numeric_checks() noexcept -> bool
{
  constexpr std::array<std::uint8_t, 3> words{ 255, 0, 2 };
  constexpr std::array<std::uint8_t, 3> residuals{ 255, 1, 1 };
  std::array<std::uint8_t, 3> output{};
  constexpr std::array<std::byte, 8> original{ std::byte{ 1 }, std::byte{ 1 } };
  constexpr std::array<std::byte, 8> planes{ std::byte{ 3 } };
  std::array<std::byte, 8> bytes{};
  auto const short_span = numeric::inverse_differences(std::span(words), std::span(output).subspan(1));
  return short_span.error_if() != nullptr && *short_span.error_if() == failure{ errc::capacity_exceeded, field::output }
         && numeric::second_differences(std::span(words), output).has_value() && output == residuals
         && numeric::inverse_second_differences(std::span(residuals), output).has_value() && output == words
         && numeric::bit_shuffle(original, 1, bytes).has_value() && bytes == planes
         && numeric::bit_unshuffle(planes, 1, bytes).has_value() && bytes == original;
}

inline auto packing_checks() noexcept -> bool
{
  constexpr std::array<std::uint64_t, 3> values{ 1, 2, 7 };
  constexpr std::array<std::byte, 2> wire{ std::byte{ 0xd1 }, std::byte{ 1 } };
  std::array<std::byte, 16> bytes{};
  std::array<std::uint64_t, 3> restored{};
  auto const fixed = packing::pack(values, 3, bytes);
  if (!fixed.has_value() || *fixed.value_if() != 2 || bytes.front() != wire.front() || bytes.at(1) != wire.back()
      || !packing::unpack(wire, 3, 3, restored).has_value() || restored != values) {
    return false;
  }
  auto const frames = packing::encode_for(values, bytes);
  if (!frames.has_value() || *frames.value_if() != 11
      || !packing::decode_for(std::span(bytes).first(11), 3, restored).has_value() || restored != values) {
    return false;
  }
  auto const simple = packing::encode_simple8b(values, bytes);
  auto const small = packing::decode_simple8b({}, 1, {});
  return small.error_if() != nullptr && *small.error_if() == failure{ errc::capacity_exceeded, field::output }
         && simple.has_value() && *simple.value_if() == 8 && bytes.at(7) == std::byte{ 0xd0 }
         && packing::decode_simple8b(std::span(bytes).first(8), 3, restored).has_value() && restored == values;
}

inline auto timeseries_checks() noexcept -> bool
{
  constexpr std::array<timeseries::sample, 2> samples{ { { .timestamp_ = 0, .value_bits_ = 0 },
    { .timestamp_ = 0, .value_bits_ = 1 } } };
  std::array<std::byte, 26> wire{};
  wire.at(24) = std::byte{ 0xff };
  wire.back() = std::byte{ 2 };
  std::array<std::byte, 26> output{};
  std::array<timeseries::sample, 2> restored{};
  auto const size = timeseries::encode(samples, output);
  if (!size.has_value() || *size.value_if() != wire.size() || wire != output
      || !timeseries::decode(wire, 2, restored).has_value() || restored != samples) {
    return false;
  }
  wire.back() |= std::byte{ 1 };
  auto const bad = timeseries::decode(wire, 2, restored);
  return bad.error_if() != nullptr && *bad.error_if() == failure{ errc::invalid_payload, field::padding, 207 };
}

inline auto integer_checks() noexcept -> bool
{
  bit_reader reader;
  constexpr std::array wire{ std::byte{ 0xa6 } };
  constexpr std::array<std::uint64_t, 3> values{ 1, 2, 3 };
  std::array<std::uint64_t, 3> decoded{};
  if (!reader.reset(wire, 7).has_value() || !integer::read_gamma_sequence(reader, 3, decoded).has_value()
      || decoded != values) {
    return false;
  }
  auto const exhausted = reader.read_bit();
  if (exhausted.error_if() == nullptr || *exhausted.error_if() != failure{ errc::truncated_input, field::input, 7 }) {
    return false;
  }
  std::array<std::byte, 1> encoded{};
  bit_writer writer{ std::span(encoded) };
  if (!integer::write_gamma_sequence(writer, values).has_value()) { return false; }
  auto const end = writer.finish();
  if (!end.has_value() || *end.value_if() != 1 || encoded != wire || !reader.reset(wire, 7).has_value()) {
    return false;
  }
  auto const limit = integer::read_rice(reader, 0, { 0 });
  return limit.error_if() != nullptr
         && *limit.error_if() == failure{ errc::codeword_limit_exceeded, field::integer, 0 };
}

inline auto utility_checks() noexcept -> int
{
  if (!bwt_checks()) { return 101; }
  if (!mtf_checks()) { return 103; }
  if (!mtf_forward_checks()) { return 104; }
  if (!numeric_checks()) { return 105; }
  if (!packing_checks()) { return 106; }
  if (!integer_checks()) { return 108; }
  if (!timeseries_checks()) { return 107; }
  return 0;
}

// NOLINTEND(cppcoreguidelines-avoid-magic-numbers,readability-magic-numbers)
}// namespace dacoexec::test
#endif
