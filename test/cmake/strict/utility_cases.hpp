#ifndef DACOEXEC_TEST_UTILITY_CASES_HPP
#define DACOEXEC_TEST_UTILITY_CASES_HPP
#include <array>
#include <cstddef>
#include <cstdint>
#include <dacoexec/bwt.hpp>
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

inline auto utility_checks() noexcept -> int
{
  if (!bwt_checks()) { return 101; }
  return 0;
}

// NOLINTEND(cppcoreguidelines-avoid-magic-numbers,readability-magic-numbers)
}// namespace dacoexec::test
#endif
