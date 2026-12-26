#include "../test/support/archive_cases.hpp"
#include "../test/support/native_body.hpp"
#include "encode_schedules.hpp"
#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <dacoexec/context_range.hpp>
#include <dacoexec/context_range_decoder.hpp>
#include <dacoexec/detail/arithmetic/range/candidate.hpp>
#include <dacoexec/detail/arithmetic/range/parameters.hpp>
#include <dacoexec/detail/codec/native_fields.hpp>
#include <dacoexec/detail/context_range/input_frame.hpp>
#include <dacoexec/detail/context_range/pack.hpp>
#include <dacoexec/detail/ppm3/input_frame.hpp>
#include <dacoexec/detail/ppm3/pack.hpp>
#include <dacoexec/ppm3.hpp>
#include <dacoexec/ppm3_decoder.hpp>
#include <span>
#include <vector>

// NOLINTNEXTLINE(readability-identifier-naming) Entry point required by libFuzzer.
extern "C" auto LLVMFuzzerTestOneInput(std::uint8_t const *data, std::size_t size) -> int
{
  namespace detail = dacoexec::detail;
  namespace context_range = dacoexec::context_range;
  namespace ppm3 = dacoexec::ppm3;
  constexpr std::size_t frame_limit = 1024;
  constexpr std::size_t limit = 4096;
  if (size > limit) { return 0; }
  auto const input = std::as_bytes(std::span(data, size));
  auto const check = [&]<class Model, class Body, class Decoder, detail::codec::native_kind kind>(
                       std::size_t shifts, auto options) -> void {
    detail::arithmetic::range_candidate<Model, kind> candidate;
    constexpr auto flush = detail::arithmetic::range_flush_bytes;
    if (!candidate.pack(input, (shifts * size) + flush).has_value()) { std::abort(); }
    std::vector<std::byte> restored(size);
    if (!dacoexec::test::unpack_body<Body>(candidate.payload_, restored, kind).has_value()
        || !std::ranges::equal(restored, input)) {
      std::abort();
    }
    auto const wire = dacoexec::test::encode_schedules(input, options);
    if (!std::ranges::equal(input, dacoexec::test::valid_archive<Decoder>(wire, { frame_limit, limit }))) {
      std::abort();
    }
  };
  auto const both = [&]<detail::codec::native_kind kind>() -> void {
    constexpr std::size_t ppm_shifts = 10;
    check.
      operator()<detail::context_range::output_model, detail::context_range::packed_body, context_range::decoder, kind>(
        2,
        context_range::encode_options{
          .block_size_ = frame_limit, .coder_ = static_cast<context_range::entropy_coder>(kind) });
    check.operator()<detail::ppm3::output_model, detail::ppm3::packed_body, ppm3::decoder, kind>(
      ppm_shifts, ppm3::encode_options{ .block_size_ = frame_limit, .coder_ = static_cast<ppm3::entropy_coder>(kind) });
  };
  both.operator()<detail::codec::native_kind::compressed>();
  both.operator()<detail::codec::native_kind::alternate>();
  return 0;
}
