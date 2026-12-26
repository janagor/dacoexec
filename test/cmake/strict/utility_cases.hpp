#ifndef DACOEXEC_TEST_UTILITY_CASES_HPP
#define DACOEXEC_TEST_UTILITY_CASES_HPP
#include <array>
#include <cstddef>
#include <cstdint>
#include <dacoexec/bwt.hpp>
#include <dacoexec/mtf.hpp>
#include <dacoexec/result.hpp>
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

inline auto utility_checks() noexcept -> int
{
  if (!bwt_checks()) { return 101; }
  if (!mtf_checks()) { return 103; }
  if (!mtf_forward_checks()) { return 104; }
  return 0;
}

// NOLINTEND(cppcoreguidelines-avoid-magic-numbers,readability-magic-numbers)
}// namespace dacoexec::test
#endif
