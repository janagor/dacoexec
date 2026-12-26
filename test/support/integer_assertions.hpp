#ifndef DACOEXEC_TEST_INTEGER_ASSERTIONS_HPP
#define DACOEXEC_TEST_INTEGER_ASSERTIONS_HPP
#include <catch2/catch_test_macros.hpp>
#include <dacoexec/result.hpp>
#include <stdexcept>

namespace dacoexec::test {
template<class T> constexpr auto valid_integer(result<T> status) -> T
{
  if (!status.has_value()) { throw std::logic_error("Unexpected integer coding failure"); }
  return *status.value_if();
}

template<class T> void reject_integer(result<T> status, errc expected)
{
  REQUIRE(status.error_if());
  CHECK(status.error_if()->code_ == expected);
}
}// namespace dacoexec::test
#endif
