//! Test one bounded body without adding an archive header or checksum.
#ifndef DACOEXEC_TEST_NATIVE_BODY_HPP
#define DACOEXEC_TEST_NATIVE_BODY_HPP
#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <dacoexec/detail/codec/frame_header.hpp>
#include <dacoexec/detail/codec/input_frame.hpp>
#include <dacoexec/detail/codec/native_fields.hpp>
#include <dacoexec/detail/codec/step.hpp>
#include <dacoexec/detail/support/byte.hpp>
#include <dacoexec/errc.hpp>
#include <dacoexec/result.hpp>
#include <span>
#include <stdexcept>
#include <vector>

namespace dacoexec::test {
// Expose even expanded candidates in tests. The widest grouping is
// the D781 three-byte pair, which consumes at least one source byte.
template<auto pack> auto pack_body(std::span<std::byte const> input) -> std::vector<std::byte>
{
  constexpr auto width = 3U;
  if (input.size() > detail::codec::native_max_frame) { throw std::logic_error("Fixture frame too large"); }
  std::vector<std::byte> packed(input.size() * width);
  auto const count = pack(input, packed);
  if (!input.empty() && count == 0) { throw std::logic_error("Expected a complete candidate"); }
  packed.resize(count);
  return packed;
}

template<class Payload>
auto unpack_body(std::span<std::byte const> input,
  std::span<std::byte> plain,
  detail::codec::native_kind kind = detail::codec::native_kind::compressed,
  std::size_t metadata = 0) -> result<void>
{
  namespace codec = detail::codec;
  if (metadata > input.size() || input.size() - metadata > codec::native_max_frame
      || plain.size() > codec::native_max_frame) {
    return result<void>::fail({ errc::invalid_payload, field::payload_size });
  }
  constexpr auto offset = codec::frame_header_size * detail::support::bits_per_byte;
  codec::input_frame<Payload> frame{ .header_ = { .kind_ = kind,
                                       .uncompressed_size_ = static_cast<std::uint32_t>(plain.size()),
                                       .payload_size_ = static_cast<std::uint32_t>(input.size() - metadata) },
    .body_start_ = offset };
  codec::session state{};
  state.final_bytes_ = input.size();
  state.progress_.bit_offset_ = offset;
  codec::step_io pages{ .state_ = state, .input_ = input, .output_ = {} };
  auto const extra = frame.extra_size(std::max(input.size(), plain.size()));
  std::vector<std::byte> workspace(extra == 0 ? 0 : plain.size() + extra);
  auto const storage = extra == 0 ? plain : std::span(workspace);
  // DFE1 initializes its decoder after staging. DPC1 can select
  // ESC in four successive orders without fetching
  // a normalization byte. The next interval must emit or fail.
  constexpr unsigned max_escapes = 4;
  unsigned escapes = 0;
  while (!pages.input_.empty() || frame.pending()) {
    auto const previous = frame.produced_;
    auto const before = pages.input_.size();
    auto const status = frame.expand(pages, storage);
    if (!status.has_value()) { return status; }
    if (pages.input_.size() == before && frame.produced_ == previous) {
      if ((pages.input_.empty() && !frame.pending()) || ++escapes > max_escapes) {
        throw std::logic_error("Decoder failed to advance");
      }
    } else {
      escapes = 0;
    }
  }
  if (extra != 0) { std::ranges::copy(storage.first(plain.size()), plain.begin()); }
  if (frame.produced_ != plain.size()) { return result<void>::fail({ errc::invalid_payload, field::plain_size }); }
  return result<void>::success();
}

template<class Payload> auto valid_body(std::span<std::byte const> input, std::size_t count) -> std::vector<std::byte>
{
  std::vector<std::byte> output(count);
  if (!unpack_body<Payload>(input, output).has_value()) { throw std::logic_error("Expected a complete frame body"); }
  return output;
}

template<class Payload> auto invalid_body(std::span<std::byte const> input, std::size_t count) -> bool
{
  if (count > detail::codec::native_max_frame) { return false; }
  std::vector<std::byte> output(count);
  auto const status = unpack_body<Payload>(input, output);
  return status.error_if() != nullptr && status.error_if()->code_ == errc::invalid_payload;
}
}// namespace dacoexec::test
#endif
