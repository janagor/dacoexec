#include "../test/support/native_body.hpp"
#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <dacoexec/detail/arithmetic/coder.hpp>
#include <dacoexec/detail/arithmetic/input_frame.hpp>
#include <dacoexec/detail/arithmetic/payload.hpp>
#include <dacoexec/detail/codec/native_fields.hpp>
#include <dacoexec/detail/model/entropy_table.hpp>
#include <span>
#include <vector>

extern "C" auto LLVMFuzzerTestOneInput(std::uint8_t const *data, std::size_t size) -> int
{
  if (size < 2) { return 0; }
  namespace impl = dacoexec::detail::arithmetic;
  auto const input = std::as_bytes(std::span(data + 1, std::min(size - 1, std::size_t{ 4096 })));
  auto const selected = data[0] % 4U;
  impl::packed_candidate candidate;
  candidate.coder_ = static_cast<impl::entropy_coder>(selected);
  // Leave room for every interval to renormalize up to 17 times per bit.
  auto const capacity = dacoexec::detail::model::maximum_metadata + 17 * input.size() + 8;
  if (!candidate.pack(input, capacity).has_value()) { std::abort(); }
  auto const metadata = candidate.metadata();
  std::vector<std::byte> body(metadata.begin(), metadata.end());
  body.insert(body.end(), candidate.payload_.begin(), candidate.payload_.end());
  std::vector<std::byte> plain(input.size());
  auto const tag = static_cast<dacoexec::detail::codec::native_kind>(selected + 1);
  if (!dacoexec::test::unpack_body<impl::packed_body>(body, plain, tag, metadata.size()).has_value()
      || !std::ranges::equal(plain, input)) {
    std::abort();
  }
  return 0;
}
