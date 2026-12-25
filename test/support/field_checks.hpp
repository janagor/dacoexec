//! Assertions for single-field DEFLATE vectors.
#ifndef DACOEXEC_TEST_FIELD_CHECKS_HPP
#define DACOEXEC_TEST_FIELD_CHECKS_HPP
#include "deflate_fields.hpp"
#include <catch2/catch_test_macros.hpp>
#include <dacoexec/result.hpp>

namespace dacoexec::test {
inline auto field_value(result<unsigned> value) -> unsigned
{
  REQUIRE(value.has_value());
  return *value.value_if();
}

inline auto field_error(result<unsigned> value) -> errc
{
  REQUIRE_FALSE(value.has_value());
  return value.error_if()->code_;
}
}// namespace dacoexec::test
#endif
