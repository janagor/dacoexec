//! Shared envelope for native codecs with all parameters inside the payload.
#ifndef DACOEXEC_CODEC_NATIVE_ARCHIVE_HPP
#define DACOEXEC_CODEC_NATIVE_ARCHIVE_HPP

#include <array>
#include <cstddef>
#include <cstdint>
#include <dacoexec/detail/byte_block.hpp>
#include <dacoexec/detail/codec/decoder_base.hpp>
#include <dacoexec/detail/codec/encoder_base.hpp>
#include <dacoexec/detail/codec/frame_header.hpp>
#include <dacoexec/detail/codec/frames_view.hpp>
#include <dacoexec/detail/io/output_sink.hpp>
#include <dacoexec/detail/support/crc32.hpp>
#include <dacoexec/error.hpp>
#include <limits>
#include <optional>
#include <ranges>
#include <span>
#include <type_traits>
#include <utility>
#include <vector>

namespace dacoexec::detail::codec {
enum class native_kind : std::uint8_t { raw = 0, compressed = 1, alternate = 2, end = 0xff };

struct native_header
{
  native_kind kind_ = native_kind::end;
  std::uint32_t uncompressed_size_ = 0;
  std::uint32_t payload_size_ = 0;
  std::uint32_t crc32_ = 0;
};

struct native_block
{
  std::uint64_t sequence_ = 0;
  std::uint64_t uncompressed_size_ = 0;
  native_kind kind_ = native_kind::raw;
  std::vector<std::byte> payload_;
};

struct native_frame
{
  native_header header_;
  native_block block_;
};

// Each function starts with fresh state. encode_payload returns the complete candidate
// or an empty vector if this input has no compressed representation.
// decode_payload must consume the entire span and check each expansion against the
// remaining declared output before writing. The decoder base also checks final size.
template<std::array<char, 4> magic,
  auto encode_payload,
  auto decode_payload,
  auto encode_alternate = nullptr,
  auto decode_alternate = nullptr>
struct native_archive
{
  using frame_type = native_frame;
  static constexpr std::size_t max_frame_size = 16U << 20U;
  static constexpr std::size_t default_block_size = 1U << 20U;
  static constexpr std::size_t archive_header_size = 8;
  static constexpr auto frame_header_size = codec::frame_header_size;
  static constexpr std::array<std::byte, archive_header_size> archive_header_bytes{ static_cast<std::byte>(magic.at(0)),
    static_cast<std::byte>(magic.at(1)),
    static_cast<std::byte>(magic.at(2)),
    static_cast<std::byte>(magic.at(3)) };

  struct options_type
  {
    std::size_t block_size_ = default_block_size;
    native_kind kind_ = native_kind::compressed;
  };

  struct decode_options_type
  {
    std::size_t max_frame_size_ = max_frame_size;
    std::uint64_t max_output_bytes_ = std::numeric_limits<std::uint64_t>::max();
  };

  static constexpr auto cursor_message = "Missing frame input cursor";
  static constexpr auto truncated_message = "Truncated native archive";
  static constexpr auto sequence_message = "Frame sequence overflow";
  static constexpr auto limit_message = "Invalid frame size limit";

  [[nodiscard]] static auto checksum_message() noexcept -> char const * { return "Native frame checksum mismatch"; }

  // The shared stream and view entry points already check block size.
  static constexpr bool has_alternate = !std::is_null_pointer_v<decltype(encode_alternate)>;
  static_assert(has_alternate == !std::is_null_pointer_v<decltype(decode_alternate)>);

  [[nodiscard]] static constexpr auto compressed(native_kind kind) noexcept -> bool
  { return kind == native_kind::compressed || (has_alternate && kind == native_kind::alternate); }

  static auto validate_options(options_type const &options) -> void
  {
    if (!compressed(options.kind_)) { throw exception(errc::unsupported_coder, "Unsupported native coding profile"); }
  }

  [[nodiscard]] static auto metadata_size([[maybe_unused]] native_frame const &frame) noexcept -> std::size_t
  { return 0; }

  struct encoder : encoder_base<encoder, native_block>
  {
    explicit encoder(native_kind kind = native_kind::compressed) : kind_(kind) {}

    [[nodiscard]] auto try_encode(std::span<std::byte const> input) const -> std::optional<native_block>
    {
      auto function = encode_payload;
      if constexpr (has_alternate) {
        if (kind_ == native_kind::alternate) { function = encode_alternate; }
      }
      auto payload = function(input);
      if (payload.empty()) { return std::nullopt; }
      return native_block{ .kind_ = kind_, .payload_ = std::move(payload) };
    }

    [[nodiscard]] static auto metadata_size([[maybe_unused]] native_block const &block) noexcept -> std::size_t
    { return 0; }

  private:
    native_kind kind_;
  };

  struct decoder : decoder_base<decoder, native_block>
  {
    decoder() = default;

    [[nodiscard]] static auto output_limit_message() noexcept -> char const * { return "Native frame exceeds limit"; }

    [[nodiscard]] static auto raw_size_message() noexcept -> char const * { return "Invalid RAW size"; }

    [[nodiscard]] static auto is_raw(native_block const &block) noexcept -> bool
    { return block.kind_ == native_kind::raw; }

    static auto validate(native_block const &block) -> void
    {
      if (!is_raw(block) && !compressed(block.kind_)) {
        throw exception(errc::invalid_payload, "Invalid native block kind");
      }
    }

    [[nodiscard]] static auto decode_compressed(native_block const &block, [[maybe_unused]] std::size_t limit)
      -> std::vector<std::byte>
    {
      auto function = decode_payload;
      if constexpr (has_alternate) {
        if (block.kind_ == native_kind::alternate) { function = decode_alternate; }
      }
      return function(block.payload_, static_cast<std::size_t>(block.uncompressed_size_));
    }
  };

  [[nodiscard]] static auto encode_frame(byte_block block, options_type const &options) -> native_frame
  {
    if (block.bytes_.empty() || block.bytes_.size() > max_frame_size) {
      throw exception(errc::invalid_frame, "Invalid native block size");
    }
    auto const crc = support::crc32(block.bytes_);
    auto encoded = encoder{ options.kind_ }.encode(std::move(block));
    // RAW fallback guarantees P <= N <= max_frame_size before either narrowing.
    native_header const header{ .kind_ = encoded.kind_,
      .uncompressed_size_ = static_cast<std::uint32_t>(encoded.uncompressed_size_),
      .payload_size_ = static_cast<std::uint32_t>(encoded.payload_.size()),
      .crc32_ = crc };
    return { header, std::move(encoded) };
  }

  template<io::byte_output_sink Sink> static auto write_archive_header(Sink &sink) -> void
  { io::write_bytes(sink, archive_header_bytes); }

  template<io::byte_output_sink Sink> static auto write_frame(Sink &sink, native_frame const &frame) -> void
  {
    io::write_bytes(sink, encode_frame_header(frame.header_));
    io::write_bytes(sink, frame.block_.payload_);
  }

  template<io::byte_output_sink Sink> static auto write_end(Sink &sink) -> void
  { io::write_bytes(sink, encode_frame_header(native_header{})); }

  static auto read_archive_header(std::array<std::byte, archive_header_size> const &bytes) -> void
  {
    if (bytes != archive_header_bytes) { throw exception(errc::invalid_archive, "Invalid native archive header"); }
  }

  [[nodiscard]] static auto is_end(native_header const &header) noexcept -> bool
  { return header.kind_ == native_kind::end; }

  [[nodiscard]] static auto read_frame_header(std::span<std::byte const, frame_header_size> bytes, std::size_t limit)
    -> native_header
  {
    auto const header = decode_frame_header<native_header>(bytes);
    auto const plain = header.uncompressed_size_;
    auto const payload = header.payload_size_;
    if (is_end(header)) {
      if (plain != 0 || payload != 0 || header.crc32_ != 0) {
        throw exception(errc::invalid_frame, "Nonzero END fields");
      }
      return header;
    }
    if (header.kind_ != native_kind::raw && !compressed(header.kind_)) {
      throw exception(errc::invalid_frame, "Unknown native frame tag");
    }
    if (plain == 0 || payload == 0 || plain > max_frame_size || payload > max_frame_size
        || (header.kind_ == native_kind::raw && plain != payload)) {
      throw exception(errc::invalid_frame, "Invalid native frame sizes");
    }
    if (plain > limit || payload > limit) {
      throw exception(errc::output_limit_exceeded, "Frame exceeds configured size limit");
    }
    return header;
  }

  // No metadata precedes the P bytes read by frame_parser.
  static auto read_metadata([[maybe_unused]] auto &reader, native_frame &frame) noexcept -> void
  { frame.block_.kind_ = frame.header_.kind_; }

  template<std::ranges::viewable_range R> [[nodiscard]] static auto frames(R &&source, std::size_t limit)
  { return std::forward<R>(source) | frames_closure<native_archive>{ limit }; }

  [[nodiscard]] static auto decode_block(native_block block, std::size_t limit) -> byte_block
  { return decoder{}.decode(std::move(block), limit); }
};
}// namespace dacoexec::detail::codec
#endif// DACOEXEC_CODEC_NATIVE_ARCHIVE_HPP
