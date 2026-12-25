// Count live requested bytes, including over-aligned allocations, above a caller-owned baseline.
#ifndef DACOEXEC_TEST_PEAK_ALLOCATIONS_HPP
#define DACOEXEC_TEST_PEAK_ALLOCATIONS_HPP
#include <cstddef>

namespace dacoexec::test {
struct allocation_counters
{
  std::size_t retained_ = 0;
  std::size_t attempts_ = 0;
  std::size_t peak_ = 0;
};

inline auto allocation_statistics() -> allocation_counters &
{
  static allocation_counters counters;
  return counters;
}

class peak_allocations
{
  std::size_t baseline_ = allocation_statistics().retained_;
  std::size_t initial_attempts_ = allocation_statistics().attempts_;


public:
  peak_allocations() { allocation_statistics().peak_ = baseline_; }

  [[nodiscard]] auto attempts() const noexcept -> std::size_t
  { return allocation_statistics().attempts_ - initial_attempts_; }

  [[nodiscard]] auto bytes() const noexcept -> std::size_t { return allocation_statistics().peak_ - baseline_; }

  [[nodiscard]] auto released() const noexcept -> bool { return allocation_statistics().retained_ == baseline_; }
};
}// namespace dacoexec::test
#endif
