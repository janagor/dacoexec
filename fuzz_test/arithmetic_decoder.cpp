#include "../test/support/archive_schedules.hpp"
#include "../test/support/native_body.hpp"
#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <dacoexec/arithmetic/decoder.hpp>
#include <dacoexec/detail/arithmetic/input_frame.hpp>
#include <dacoexec/detail/codec/frame_header.hpp>
#include <dacoexec/detail/codec/native_fields.hpp>
#include <dacoexec/detail/model/entropy_table.hpp>
#include <dacoexec/detail/support/endian.hpp>
#include <dacoexec/errc.hpp>
#include <span>
#include <vector>

extern "C" auto LLVMFuzzerTestOneInput(std::uint8_t const *data, std::size_t size) -> int
{
  namespace impl = dacoexec::detail::arithmetic;
  namespace codec = dacoexec::detail::codec;
  using kind = codec::native_kind;
  constexpr auto limit = dacoexec::test::schedule_limit;
  auto const bytes = std::as_bytes(std::span(data, std::min(size, limit)));
  if (!dacoexec::test::check_archive_input<dacoexec::arithmetic::decoder>(bytes)) { std::abort(); }
  if (bytes.size() >= codec::frame_header_size) {
    static_cast<void>(codec::checked_native_header<impl::minima>(bytes.first<codec::frame_header_size>(), { limit }));
  }
  dacoexec::detail::model::entropy_table table;
  auto const parsed = table.parse(bytes, 0);
  if (auto const *error = parsed.error_if(); error && error->code_ != dacoexec::errc::invalid_frame) { std::abort(); }

  // Direct seeds bypass the archive header using one fixed static model
  // or a LE uint16 count followed by an adaptive or context payload.
  std::array<std::byte, limit> plain{};
  auto const probe = [&](kind tag, std::span<std::byte const> body, std::size_t count, std::size_t metadata) {
    if (count == 0 || body.size() == metadata) { return; }
    auto const result =
      dacoexec::test::unpack_body<impl::packed_body>(body, std::span(plain).first(count), tag, metadata);
    if (auto const *error = result.error_if(); error && error->code_ != dacoexec::errc::invalid_payload) {
      std::abort();
    }
  };
  constexpr std::array<unsigned char, 9> fixed{ 2, 2, 0, 0, 0, 0, 1, 2, 0 };
  auto const prefix = std::as_bytes(std::span(fixed));
  std::vector<std::byte> body(prefix.begin(), prefix.end());
  body.insert(body.end(), bytes.begin(), bytes.end());
  probe(kind::compressed, body, 256, prefix.size());
  if (bytes.size() >= 2) {
    auto const count = dacoexec::detail::support::read_u16_le(bytes.first<2>());
    probe(kind::alternate, bytes.subspan(2), count, 0);
    probe(kind::fourth, bytes.subspan(2), count, 0);
  }
  return 0;
}
