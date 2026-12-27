#include "../test/support/seven_zip_schedules.hpp"
#include <array>
#include <cstddef>
#include <cstdlib>
#include <dacoexec/detail/support/crc32.hpp>
#include <dacoexec/encoder.hpp>
#include <dacoexec/seven_zip.hpp>
#include <dacoexec/xz/decoder.hpp>
#include <span>
#include <vector>

// NOLINTBEGIN(cppcoreguidelines-avoid-magic-numbers,readability-magic-numbers) Schedule selectors.
// NOLINTNEXTLINE(readability-identifier-naming) libFuzzer entry point.
extern "C" auto LLVMFuzzerTestOneInput(unsigned char const *data, std::size_t size) -> int
{
  namespace archive = dacoexec::seven_zip;
  if (size > 4096) { return 0; }
  auto const input = std::as_bytes(std::span(data, size));
  auto const mode = input.empty() ? 0U : std::to_integer<unsigned>(input.front());
  auto const split = size / 2;
  std::array const files{
    archive::file{ .name_ = "one", .data_ = input.first(split), .method_ = static_cast<archive::method>(mode % 3) },
    archive::file{
      .name_ = "two", .data_ = input.subspan(split), .method_ = static_cast<archive::method>((mode / 3) % 3) }
  };
  std::vector<std::byte> wire;
  auto const sink = [&](std::span<std::byte const> part) -> dacoexec::write_result {
    wire.insert(wire.end(), part.begin(), part.end());
    return { .accepted_ = part.size() };
  };
  archive::encode_options options{};
  options.limits_ = dacoexec::test::seven_zip_limits;
  options.properties_.dictionary_size_ = 4096;
  if ((mode & 16U) != 0) { options.filters_.delta_distance_ = mode + 1; }
  if ((mode & 32U) != 0) { options.filters_.branch_ = dacoexec::xz::bcj::arm; }
  if ((mode & 64U) != 0) { options.filters_.branch_ = dacoexec::xz::bcj::powerpc; }
  auto const encoded = archive::encode(files, sink, options);
  if (!encoded.has_value() || encoded.value_if()->output_bytes_ != wire.size()) { std::abort(); }
  auto const seen = dacoexec::test::observe_seven_zip(wire, { .split_ = wire.size() / 2, .quota_ = 8 });
  if (seen.error_ || seen.entries_ != 2 || seen.bytes_ != size || seen.verified_ != size
      || seen.hash_ != dacoexec::detail::support::crc32(input)) {
    std::abort();
  }
  return 0;
}

// NOLINTEND(cppcoreguidelines-avoid-magic-numbers,readability-magic-numbers)
