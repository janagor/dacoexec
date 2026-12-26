// Inspection for valid encoder fixtures. No decoding or payload validation.
#ifndef DACOEXEC_TEST_ANS_FRAMES_HPP
#define DACOEXEC_TEST_ANS_FRAMES_HPP
#include <cstddef>
#include <dacoexec/detail/codec/frame_header.hpp>
#include <dacoexec/detail/codec/native_fields.hpp>
#include <dacoexec/detail/model/entropy_table.hpp>
#include <span>
#include <stdexcept>
#include <vector>

namespace dacoexec::test {
inline auto dan_headers(std::span<std::byte const> wire) -> std::vector<detail::codec::native_header>
{
  namespace frame = detail::codec;
  std::vector<frame::native_header> headers;
  if (wire.size() < frame::native_archive_size) { throw std::logic_error("Missing DAN1 prefix"); }
  wire = wire.subspan(frame::native_archive_size);
  while (wire.size() >= frame::frame_header_size) {
    auto const header = frame::decode_frame_header<frame::native_header>(wire.first<frame::frame_header_size>());
    wire = wire.subspan(frame::frame_header_size);
    if (header.kind_ == frame::native_kind::end && wire.empty()) { return headers; }
    std::size_t body = header.payload_size_;
    if (header.kind_ != frame::native_kind::raw) {
      constexpr auto prefix = detail::model::prefix_bytes;
      if (wire.size() < prefix) { break; }
      auto const size = detail::model::metadata_length(wire.first<prefix>(), 0);
      if (!size.has_value()) { break; }
      body += *size.value_if();
    }
    if (body > wire.size()) { break; }
    headers.push_back(header);
    wire = wire.subspan(body);
  }
  throw std::logic_error("Incomplete DAN1 fixture");
}
}// namespace dacoexec::test
#endif
