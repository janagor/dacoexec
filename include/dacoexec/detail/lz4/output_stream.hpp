//! Independent LZ4 blocks in one checksummed frame.
#ifndef DACOEXEC_DETAIL_LZ4_OUTPUT_STREAM_HPP
#define DACOEXEC_DETAIL_LZ4_OUTPUT_STREAM_HPP
#include <array>
#include <cstddef>
#include <cstdint>
#include <dacoexec/detail/codec/encode_io.hpp>
#include <dacoexec/detail/lz/encode_frame.hpp>
#include <dacoexec/detail/lz4/encode.hpp>
#include <dacoexec/detail/lz4/format.hpp>
#include <dacoexec/detail/lz4/input_descriptor.hpp>
#include <dacoexec/detail/lz4/xxh32.hpp>
#include <dacoexec/detail/support/endian.hpp>
#include <dacoexec/encoder.hpp>
#include <dacoexec/result.hpp>
#include <stop_token>
#include <vector>

namespace dacoexec::detail::lz4 {
[[nodiscard]] inline auto checked_id(std::size_t maximum) noexcept -> result<std::byte>
{
  for (std::size_t index = 0; index < maxima.size(); ++index) {
    if (maxima.at(index) == maximum) { return result<std::byte>::success(identifiers.at(index)); }
  }
  return result<std::byte>::fail({ errc::invalid_argument, field::limits });
}

template<class Output> struct frame_writer
{
  Output output_;
  std::byte id_{};
  xxh32 hash_{};
  std::vector<std::byte> encoded_;

  auto start() -> result<void>
  {
    std::array const fields{ version | independent | content_check, id_ };
    auto const magic = output_.write(support::write_u32_le(frame_magic));
    if (!magic.has_value()) { return magic; }
    auto const flags = output_.write(fields);
    if (!flags.has_value()) { return flags; }
    return output_.write(std::array{ header_check(fields) });
  }

  auto write(block plain, bool /* final */) -> result<void>
  {
    auto const candidate = pack(plain, encoded_);
    if (!candidate.has_value()) { return candidate; }
    bool const stored = encoded_.size() >= plain.size();
    auto const bytes = stored ? plain : block(encoded_);
    auto const length =
      output_.write(support::write_u32_le(static_cast<std::uint32_t>(bytes.size()) | (stored ? stored_flag : 0U)));
    if (!length.has_value()) { return length; }
    hash_.update(plain);
    return output_.write(bytes);
  }

  auto finish(encode_statistics const & /* statistics */) -> result<void>
  {
    auto const end = output_.write(support::write_u32_le(0));
    if (!end.has_value()) { return end; }
    return output_.write(support::write_u32_le(hash_.digest()));
  }
};

template<encode_source Source, encode_sink Sink>
auto write_frame(Source &source, Sink &sink, auto options, std::stop_token const &stop) -> codec::encode_result
{
  auto const identifier = checked_id(options.block_size_);
  if (auto const *error = identifier.error_if()) { return codec::encode_result::fail(*error); }
  return lz::encode_frame(source, sink, options, stop, maxima.back(), [&](auto output) -> auto {
    return frame_writer{ output, *identifier.value_if(), {}, {} };
  });
}
}// namespace dacoexec::detail::lz4
#endif
