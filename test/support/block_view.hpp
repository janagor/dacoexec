#ifndef DACOEXEC_TEST_BLOCK_VIEW_HPP
#define DACOEXEC_TEST_BLOCK_VIEW_HPP
#include <cstddef>
#include <dacoexec/views.hpp>
#include <stdexcept>

namespace dacoexec::test {
constexpr auto split_bytes(std::size_t size)
{
  auto const adaptor = dacoexec::views::blocks(size);
  if (!adaptor.has_value()) { throw std::logic_error("Test needs a nonzero block size"); }
  return *adaptor.value_if();
}
}// namespace dacoexec::test
#endif
