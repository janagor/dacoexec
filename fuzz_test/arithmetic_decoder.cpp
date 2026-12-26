#include "../test/support/archive_schedules.hpp"
#include "error_policy.hpp"
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <dacoexec/arithmetic_decoder.hpp>
#include <dacoexec/detail/arithmetic/archive_format.hpp>
#include <dacoexec/detail/arithmetic/binary/context/codec.hpp>
#include <dacoexec/detail/arithmetic/range/adaptive/codec.hpp>
#include <dacoexec/detail/codec/stream.hpp>
#include <span>

namespace {
namespace arithmetic = dacoexec::detail::arithmetic;
constexpr std::size_t output_limit = 64U << 10U;

}// namespace

extern "C" auto LLVMFuzzerTestOneInput(std::uint8_t const *data, std::size_t size) -> int
{
  auto const bytes = std::as_bytes(std::span(data, size));
  if (!dacoexec::test::check_archive_input<dacoexec::arithmetic::decoder>(bytes)) { std::abort(); }
  if (bytes.size() >= arithmetic::frame_header_size) {
    static_cast<void>(dacoexec::detail::codec::checked_native_header<arithmetic::minima>(
      bytes.first<arithmetic::frame_header_size>(), { output_limit }));
  }
  try {
    static_cast<void>(arithmetic::deserialize_model(bytes));
  } catch (dacoexec::exception const &error) {
    if (error.code() != dacoexec::errc::invalid_payload) { throw; }
  }

  // Decode arbitrary (including truncated) payloads with valid fixed intervals.
  static auto const probabilities = [] {
    arithmetic::static_model::table_type frequencies{};
    frequencies.at(0) = 1;
    frequencies.at(1) = 3;
    return arithmetic::static_model{ frequencies, 2 };
  }();
  try {
    static_cast<void>(arithmetic::decode_block(bytes, probabilities, 256, output_limit));
  } catch (dacoexec::exception const &error) {
    if (error.code() != dacoexec::errc::invalid_payload) { throw; }
  }
  // Direct adaptive seeds use a LE uint16 symbol count followed by the payload.
  // The full count range stays below output_limit and can cross rescaling.
  if (bytes.size() >= 2) {
    auto const count = std::to_integer<std::size_t>(bytes[0]) | (std::to_integer<std::size_t>(bytes[1]) << 8U);
    try {
      static_cast<void>(arithmetic::decode_context_binary_block(bytes.subspan(2), count, output_limit));
    } catch (dacoexec::exception const &error) {
      if (error.code() != dacoexec::errc::invalid_payload) { throw; }
    }
    try {
      static_cast<void>(arithmetic::decode_adaptive_block(bytes.subspan(2), count, output_limit));
    } catch (dacoexec::exception const &error) {
      if (error.code() != dacoexec::errc::invalid_payload) { throw; }
    }
  }
  return 0;
}
