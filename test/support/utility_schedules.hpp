#ifndef DACOEXEC_TEST_UTILITY_SCHEDULES_HPP
#define DACOEXEC_TEST_UTILITY_SCHEDULES_HPP
#include "archive_schedules.hpp"
#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <dacoexec/bit.hpp>
#include <dacoexec/bwt.hpp>
#include <dacoexec/detail/support/endian.hpp>
#include <dacoexec/errc.hpp>
#include <dacoexec/integer.hpp>
#include <dacoexec/numeric.hpp>
#include <dacoexec/packing.hpp>
#include <dacoexec/result.hpp>
#include <dacoexec/timeseries.hpp>
#include <initializer_list>
#include <span>

namespace dacoexec::test {
inline auto check_bwt_inverse(std::span<std::byte const> bytes) -> bool
{
  constexpr auto width = sizeof(std::uint32_t);
  if (bytes.size() < width || bytes.size() > schedule_limit) { return true; }
  auto const row = detail::support::read_u32_le(bytes.first<width>());
  auto const column = bytes.subspan(width);
  auto const work = replay_storage(column.size() + bwt::workspace_size(column.size()));
  auto const status = bwt::inverse(column, row, work.first(column.size()), work.subspan(column.size()));
  if (row != 0 && row >= column.size()) {
    return status.error_if() != nullptr && *status.error_if() == failure{ errc::invalid_argument, field::primary_row };
  }
  return status.has_value();
}

inline auto check_numeric_layout(std::span<std::byte const> input) -> bool
{
  if (input.empty() || input.size() > schedule_limit) { return true; }
  auto const width = std::to_integer<unsigned>(input.front());
  auto const block = input.subspan(1);
  bool const valid =
    (width == 1 || width == 2 || width == 4 || width == sizeof(std::uint64_t)) && block.size() % width == 0;
  auto output = replay_storage(block.size());
  constexpr std::array transforms{
    numeric::byte_shuffle, numeric::byte_unshuffle, numeric::bit_shuffle, numeric::bit_unshuffle
  };
  return std::ranges::all_of(transforms, [&](auto transform) -> bool {
    auto const status = transform(block, width, output);
    return status.has_value() == valid
           && (valid || *status.error_if() == failure{ errc::invalid_argument, field::limits });
  });
}

inline auto check_packing(std::span<std::byte const> input) -> bool
{
  constexpr std::size_t prefix = 3;
  constexpr unsigned bits = 8;
  constexpr packing::decode_options options{ .max_input_bytes_ = schedule_limit,
    .max_words_ = schedule_limit / sizeof(std::uint64_t) };
  if (input.size() < prefix || input.size() > schedule_limit) { return true; }
  auto const width = std::to_integer<unsigned>(input.front());
  auto const count = std::to_integer<std::size_t>(input.subspan(1).front())
                     + (std::to_integer<std::size_t>(input.first(prefix).back()) << bits);
  auto const block = input.subspan(prefix);
  std::array<std::uint64_t, options.max_words_> output{};
  auto const valid = [count, block](result<void> status, errc extra) -> bool {
    if (status.has_value()) { return count <= options.max_words_; }
    auto const error = *status.error_if();
    if (error.has_offset_ && error.bit_offset_ > block.size() * bits) { return false; }
    return error.code_ == errc::invalid_payload || error.code_ == errc::truncated_input
           || error.code_ == errc::output_limit_exceeded || error.code_ == extra;
  };
  return valid(packing::unpack(block, width, count, output, options), errc::invalid_argument)
         && valid(packing::decode_for(block, count, output, options), errc::numeric_overflow)
         && valid(packing::decode_simple8b(block, count, output, options), errc::invalid_payload);
}

inline auto check_timeseries(std::span<std::byte const> input) -> bool
{
  namespace ts = dacoexec::timeseries;
  constexpr unsigned bits = 8;
  constexpr ts::decode_options options{ .max_input_bytes_ = schedule_limit,
    .max_samples_ = schedule_limit / sizeof(ts::sample) };
  if (input.size() < 2 || input.size() > schedule_limit) { return true; }
  auto const count =
    std::to_integer<std::size_t>(input.front()) + (std::to_integer<std::size_t>(input.first(2).back()) << bits);
  auto const block = input.subspan(2);
  std::array<ts::sample, options.max_samples_> output{};
  auto const status = ts::decode(block, count, output, options);
  if (status.has_value()) { return count <= options.max_samples_; }
  auto const error = *status.error_if();
  if (error.has_offset_ && error.bit_offset_ > block.size() * bits) { return false; }
  return error.code_ == errc::invalid_payload || error.code_ == errc::numeric_overflow
         || error.code_ == errc::truncated_input || error.code_ == errc::output_limit_exceeded;
}

inline auto check_integer(std::span<std::byte const> input) -> bool
{
  namespace codes = dacoexec::integer;
  constexpr unsigned orders = 64;
  constexpr unsigned bits = 8;
  if (input.empty() || input.size() > schedule_limit) { return true; }
  auto const order = std::to_integer<unsigned>(input.front()) % orders;
  auto const payload = input.subspan(1);
  auto const valid = (payload.size() * bits) - (payload.empty() ? 0U : std::to_integer<unsigned>(input.back()) % bits);
  enum class family : std::uint8_t { ordinary, leb128, unary };
  auto const check = [&](auto decode, family kind = family::ordinary) -> bool {
    bit_reader reader;
    if (!reader.reset(payload, valid).has_value()) { return false; }
    auto const status = decode(reader);
    if (status.has_value()) { return reader.remaining_bits() < valid; }
    auto const error = *status.error_if();
    if (!error.has_offset_ || error.bit_offset_ > valid) { return false; }
    if (error.code_ == errc::truncated_input) { return error.field_ == field::input && error.bit_offset_ == valid; }
    if (error.field_ != field::integer) { return false; }
    if (error.code_ == errc::invalid_payload) { return kind == family::leb128; }
    if (error.code_ == errc::codeword_limit_exceeded) { return kind == family::unary; }
    return error.code_ == errc::numeric_overflow;
  };
  return check(codes::read_varint, family::leb128) && check(codes::read_sleb128, family::leb128)
         && check(codes::read_zigzag_uleb128, family::leb128) && check(codes::read_fibonacci)
         && check(codes::read_omega) && check(codes::read_delta) && check(codes::read_gamma)
         && check([order](auto &reader) -> auto { return codes::read_exp_golomb(reader, order); })
         && check(
           [order](auto &reader) -> auto { return codes::read_golomb(reader, order + 1, { orders }); }, family::unary)
         && check([order](auto &reader) -> auto { return codes::read_rice(reader, order, { orders }); }, family::unary);
}
}// namespace dacoexec::test
#endif
