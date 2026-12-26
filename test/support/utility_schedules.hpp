#ifndef DACOEXEC_TEST_UTILITY_SCHEDULES_HPP
#define DACOEXEC_TEST_UTILITY_SCHEDULES_HPP
#include "archive_schedules.hpp"
#include <cstddef>
#include <cstdint>
#include <dacoexec/bwt.hpp>
#include <dacoexec/detail/support/endian.hpp>
#include <dacoexec/errc.hpp>
#include <dacoexec/result.hpp>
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
}// namespace dacoexec::test
#endif
