//! Assertions for single-field DEFLATE vectors.
#ifndef DACOEXEC_TEST_FIELD_CHECKS_HPP
#define DACOEXEC_TEST_FIELD_CHECKS_HPP
#include "deflate_fields.hpp"
#include <catch2/catch_test_macros.hpp>
#include <cstddef>
#include <dacoexec/errc.hpp>
#include <dacoexec/result.hpp>
#include <functional>
#include <span>
#include <vector>

namespace dacoexec::test {
struct field_sink
{
  std::reference_wrapper<std::vector<std::byte>> output_;

  auto write(std::span<std::byte const> bytes) const -> result<void>
  {
    auto &wire = output_.get();
    wire.insert(wire.end(), bytes.begin(), bytes.end());
    return result<void>::success();
  }
};

template<class T> auto field_value(result<T> value) -> T
{
  REQUIRE(value.has_value());
  return *value.value_if();
}

template<class T> auto field_error(result<T> value) -> errc
{
  REQUIRE_FALSE(value.has_value());
  return value.error_if()->code_;
}
}// namespace dacoexec::test
#endif
