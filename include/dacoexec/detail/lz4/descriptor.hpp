//! LZ4 writer block sizes.
#ifndef DACOEXEC_DETAIL_LZ4_DESCRIPTOR_HPP
#define DACOEXEC_DETAIL_LZ4_DESCRIPTOR_HPP
#include <cstddef>
#include <dacoexec/detail/lz4/input_descriptor.hpp>
#include <dacoexec/error.hpp>

namespace dacoexec::detail::lz4 {


[[nodiscard]] inline auto block_id(std::size_t maximum) -> std::byte
{
  for (std::size_t i = 0; i < maxima.size(); ++i) {
    if (maxima.at(i) == maximum) { return identifiers.at(i); }
  }
  throw exception(errc::invalid_argument, "Invalid LZ4 frame block maximum");
}

}// namespace dacoexec::detail::lz4
#endif
