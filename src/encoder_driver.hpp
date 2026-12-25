//! Native clients adapt their own single-pass sources to encoder pages.
#ifndef DACOEXEC_SRC_ENCODER_DRIVER_HPP
#define DACOEXEC_SRC_ENCODER_DRIVER_HPP
#include <cstddef>
#include <dacoexec/detail/support/byte.hpp>
#include <dacoexec/encoder.hpp>
#include <dacoexec/errc.hpp>
#include <dacoexec/result.hpp>
#include <ranges>
#include <span>

namespace dacoexec::client {
template<class Range> class encode_reader
{
  std::ranges::iterator_t<Range> cursor_;
  std::ranges::sentinel_t<Range> end_;

public:
  explicit encode_reader(Range &source) : cursor_(std::ranges::begin(source)), end_(std::ranges::end(source)) {}

  auto operator()(std::span<std::byte> destination) -> read_result
  {
    std::size_t count = 0;
    while (count != destination.size() && cursor_ != end_) {
      destination.subspan(count++).front() =
        detail::support::to_byte(static_cast<std::ranges::range_value_t<Range>>(*cursor_));
      std::ranges::advance(cursor_, 1);
    }
    return { .count_ = count, .final_ = cursor_ == end_ };
  }
};

inline auto require_complete(result<encode_statistics> const &encoded) -> result<void>
{
  if (auto const *error = encoded.error_if()) { return result<void>::fail(*error); }
  if (encoded.value_if()->status_ != encode_status::complete) {
    return result<void>::fail({ errc::invalid_state, field::session });
  }
  return result<void>::success();
}
}// namespace dacoexec::client
#endif
