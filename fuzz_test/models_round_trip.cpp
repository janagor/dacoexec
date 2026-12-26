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
#include <dacoexec/detail/arithmetic/range/model_payload.hpp>
#include <dacoexec/detail/codec/native_fields.hpp>
#include <dacoexec/detail/context_range/pack.hpp>
#include <dacoexec/detail/ppm/model.hpp>
#include <dacoexec/detail/ppm3/model.hpp>
#include <dacoexec/ppm3.hpp>
#include <dacoexec/ppm3_decoder.hpp>
#include <span>
#include <vector>

namespace {
template<class Model> void check(std::span<std::byte const> input, auto encode, auto decode)
{
  namespace engine = dacoexec::detail::arithmetic;
  // Also exercise payloads hidden by RAW selection.
  auto const body = engine::encode_model<Model>(input);
  if (!std::ranges::equal(input, engine::decode_model<Model>(body, input.size()))) { std::abort(); }
  if (!std::ranges::equal(input, decode(encode(input)))) { std::abort(); }
}
}// namespace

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
  auto const range = [&]<unsigned order>() -> void {
    using tag = detail::codec::native_kind;
    constexpr auto kind = order == 1 ? tag::compressed : tag::alternate;
    detail::arithmetic::range_candidate<detail::context_range::output_model, kind> candidate;
    constexpr auto flush = detail::arithmetic::range_flush_bytes;
    if (!candidate.pack(input, 2 * size + flush).has_value()) { std::abort(); }
    std::vector<std::byte> restored(size);
    if (!dacoexec::test::unpack_body<detail::context_range::packed_body>(candidate.payload_, restored, kind).has_value()
        || !std::ranges::equal(restored, input)) {
      std::abort();
    }
    auto const wire = dacoexec::test::encode_schedules(input,
      context_range::encode_options{
        .block_size_ = frame_limit, .coder_ = static_cast<context_range::entropy_coder>(order) });
    if (!std::ranges::equal(
          input, dacoexec::test::valid_archive<context_range::decoder>(wire, { frame_limit, limit }))) {
      std::abort();
    }
  };
  range.operator()<1>();
  range.operator()<2>();
  auto const ppm_profile = [&]<detail::ppm::method policy>() -> void {
    check<detail::ppm3::probabilities<policy>>(
      input,
      [](auto source) -> auto {
        return ppm3::compress(source,
          { .block_size_ = frame_limit,
            .coder_ = policy == detail::ppm::method::c ? ppm3::entropy_coder::ppm_c : ppm3::entropy_coder::ppm_d });
      },
      [](auto const &wire) -> auto {
        return dacoexec::test::valid_archive<ppm3::decoder>(
          wire, { .max_frame_size_ = frame_limit, .max_output_bytes_ = limit });
      });
  };
  ppm_profile.operator()<detail::ppm::method::c>();
  ppm_profile.operator()<detail::ppm::method::d>();
  return 0;
}
