#include "../test/support/archive_schedules.hpp"
#include "../test/support/native_body.hpp"
#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <dacoexec/ans_decoder.hpp>
#include <dacoexec/detail/ans/input_frame.hpp>
#include <dacoexec/detail/model/entropy_output.hpp>
#include <span>
#include <vector>

extern "C" auto LLVMFuzzerTestOneInput(std::uint8_t const *data, std::size_t size) -> int
{
  namespace impl = dacoexec::detail::ans;
  namespace model = dacoexec::detail::model;
  namespace codec = dacoexec::detail::codec;
  auto const bytes = std::as_bytes(std::span(data, std::min(size, dacoexec::test::schedule_limit)));
  if (!dacoexec::test::check_archive_input<dacoexec::ans::decoder>(bytes)) { std::abort(); }
  if (bytes.empty()) { return 0; }

  // Also exercise arbitrary payloads directly with a fixed precision-10 model.
  constexpr std::size_t symbols = 1024;
  std::array<std::byte, symbols> output{};
  model::entropy_table table{ .frequencies_ = { 256, 768 }, .precision_ = 10 };
  model::entropy_output metadata;
  metadata.sparse(table);
  std::vector<std::byte> body(metadata.bytes().begin(), metadata.bytes().end());
  body.insert(body.end(), bytes.begin(), bytes.end());
  for (auto kind : { codec::native_kind::compressed, codec::native_kind::alternate, codec::native_kind::third }) {
    if (bytes.size() < impl::minima.at(static_cast<std::size_t>(kind) - 1)) { continue; }
    auto const status = dacoexec::test::unpack_body<impl::packed_body>(body, output, kind, metadata.bytes().size());
    if (auto const *error = status.error_if(); error && error->code_ != dacoexec::errc::invalid_payload) {
      std::abort();
    }
  }
  return 0;
}
