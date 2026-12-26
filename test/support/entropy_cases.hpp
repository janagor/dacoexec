// Shared test and benchmark fixtures for normalized byte distributions.
#ifndef DACOEXEC_TEST_ENTROPY_CASES_HPP
#define DACOEXEC_TEST_ENTROPY_CASES_HPP
#include <dacoexec/detail/model/entropy_output.hpp>
#include <dacoexec/detail/model/frequency.hpp>
#include <ranges>
#include <stdexcept>
#include <utility>
#include <vector>

namespace dacoexec::test::entropy {
using static_model = detail::model::entropy_table;
using bytes = std::vector<std::byte>;

template<class T> constexpr auto valid(result<T> status) -> T
{
  if (!status.has_value()) { throw std::logic_error("Expected a valid entropy fixture"); }
  if constexpr (!std::is_void_v<T>) { return *status.value_if(); }
}

template<detail::byte_input_range R> constexpr auto count(R &&source) -> detail::model::frequency_table
{
  detail::model::frequency_table counts{};
  valid(detail::model::accumulate_frequencies(counts, std::forward<R>(source)));
  return counts;
}

inline auto from_counts(detail::model::frequency_table const &counts,
  unsigned precision = detail::model::wire_precision) -> static_model
{
  static_model table;
  valid(detail::model::normalize_frequencies(counts, precision, table.frequencies_));
  table.precision_ = precision;
  table.accumulate();
  return table;
}

inline auto fixed(auto &&source, unsigned precision = detail::model::wire_precision) -> static_model
{ return from_counts(count(source), precision); }

inline auto metadata(static_model const &table) -> bytes
{
  detail::model::entropy_output storage;
  storage.sparse(table);
  return { storage.bytes().begin(), storage.bytes().end() };
}

}// namespace dacoexec::test::entropy
#endif
