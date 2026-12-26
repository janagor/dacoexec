#include "cmake/strict/tiff_cases.hpp"
#include "support/tiff_schedules.hpp"
#include <algorithm>
#include <array>
#include <catch2/catch_test_macros.hpp>
#include <cstddef>
#include <cstdint>
#include <dacoexec/archive.hpp>
#include <dacoexec/decoder.hpp>
#include <dacoexec/detail/support/crc32.hpp>
#include <dacoexec/detail/support/endian.hpp>
#include <dacoexec/encoder.hpp>
#include <dacoexec/errc.hpp>
#include <dacoexec/image.hpp>
#include <dacoexec/result.hpp>
#include <dacoexec/tiff.hpp>
#include <limits>
#include <span>
#include <stop_token>
#include <vector>

namespace {
namespace tiff = dacoexec::tiff;
namespace image = dacoexec::image;
namespace test = dacoexec::test;
using dacoexec::archive::memory_source;
using dacoexec::step_status;
using dacoexec::write_result;
using dacoexec::errc;
using dacoexec::field;
using bytes = std::span<std::byte const>;
using buffer = std::vector<std::byte>;

struct collector
{
  buffer file_;

  auto operator()(bytes part) -> write_result
  {
    file_.insert(file_.end(), part.begin(), part.end());
    return { .accepted_ = part.size() };
  }
};

// NOLINTBEGIN(cppcoreguidelines-avoid-magic-numbers,readability-magic-numbers) Wire vectors and boundary cases.
auto first(bytes file, tiff::limits limits = {}) -> tiff::page
{
  memory_source const source{ file };
  tiff::index index;
  REQUIRE(index.reset(file.size(), limits).has_value());
  auto const step = index.step(source, 4096);
  REQUIRE(step.has_value());
  REQUIRE(*step.value_if() == tiff::index_status::page);
  return index.current();
}

auto packed(image::view input, tiff::encode_options options = {}) -> buffer
{
  collector sink;
  auto const encoded = tiff::encode(input, sink, options);
  REQUIRE(encoded.has_value());
  REQUIRE(encoded.value_if()->status_ == dacoexec::encode_status::complete);
  REQUIRE(encoded.value_if()->output_bytes_ == sink.file_.size());
  auto const item = first(sink.file_);
  REQUIRE(encoded.value_if()->input_bytes_ == item.pixel_bytes());
  REQUIRE(encoded.value_if()->blocks_ == item.blocks());
  REQUIRE(item.bigtiff() == options.bigtiff_);
  REQUIRE(item.order() == options.order_);
  REQUIRE(item.info().compression_ == options.compression_);
  return sink.file_;
}

auto gray(bytes pixels) -> image::view
{
  return {
    .layout_ = { .width_ = static_cast<std::uint32_t>(pixels.size()), .height_ = 1, .order_ = image::order::gray },
    .pixels_ = pixels,
    .palette_ = {}
  };
}
}// namespace

TEST_CASE("TIFF checks each directory split, truncation and incompatible tag", "[tiff]")
{
  REQUIRE(test::tiff_checks() == 0);
  auto file = test::tiff_fixture();
  for (std::size_t size = 0; size < file.size(); ++size) {
    auto const cut = bytes(file).first(size);
    REQUIRE(test::observe_tiff(cut, { .split_ = size, .quota_ = 1 }).error_);
    REQUIRE(test::check_tiff_input(cut));
  }
  std::uint32_t seed = 0x9c176fabU;
  for (bool const damaged : { false, true }) {
    if (damaged) { file.at(18) = std::byte{ 2 }; }
    auto const result = test::observe_tiff(file, { .split_ = file.size(), .quota_ = 64 });
    REQUIRE(result.error_.has_value() == damaged);
    if (damaged) {
      REQUIRE(result.error_ == dacoexec::failure(errc::invalid_archive, field::payload_size, 90 * 8));
    } else {
      REQUIRE(result.hash_ == dacoexec::detail::support::crc32(bytes(file).last(1)));
    }
    for (std::size_t split = 0; split <= file.size(); ++split) {
      seed = (1664525U * seed) + 1013904223U;
      REQUIRE(test::observe_tiff(file, { .split_ = split, .quota_ = 1 + (seed % 17) }) == result);
      REQUIRE(test::observe_tiff(file, { .split_ = split, .quota_ = 1 }) == result);
    }
  }
}

TEST_CASE("TIFF diagnostics identify the offending field across every range split", "[tiff]")
{
  using dacoexec::failure;
  auto const check = [](unsigned offset, unsigned value, failure expected) -> void {
    auto damaged = test::tiff_fixture();
    damaged.at(offset) = static_cast<std::byte>(value);
    for (std::size_t split = 0; split <= damaged.size(); ++split) {
      REQUIRE(test::observe_tiff(damaged, { .split_ = split, .quota_ = 64 }).error_ == expected);
    }
    REQUIRE(test::observe_tiff(damaged, { .split_ = offset, .quota_ = 1 }).error_ == expected);
  };
  check(4, 9, { errc::invalid_archive, field::input, 32 });// First IFD offset
  check(12, 0, { errc::unsupported_coder, field::flags, 96 });// Invalid type
  check(14, 0, { errc::invalid_archive, field::table_count, 112 });// Empty field
  check(18, 0, { errc::invalid_archive, field::plain_size, 144 });// Zero width
  check(22, 0, { errc::invalid_archive, field::packet, 176 });// Duplicate tag
  check(30, 0, { errc::invalid_archive, field::plain_size, 240 });// Zero height
  check(42, 3, { errc::invalid_archive, field::plain_size, 336 });// Invalid sample depth
  check(54, 7, { errc::unsupported_coder, field::method, 432 });// JPEG
  check(66, 4, { errc::unsupported_coder, field::flags, 528 });// Transparency mask
  check(78, 99, { errc::invalid_archive, field::input, 624 });// Strip at EOF
  check(90, 0, { errc::invalid_archive, field::payload_size, 720 });// Empty strip
  check(94, 8, { errc::invalid_archive, field::frame_count, 752 });// IFD cycle
  // Conflicting tags do not establish which individual value was wrong.
  check(66, 2, { errc::invalid_archive, field::flags });// RGB with one channel
}

TEST_CASE("TIFF enforces directory and selected page limits independently", "[tiff]")
{
  auto file = test::tiff_fixture();
  memory_source const source{ file };
  tiff::limits const exact{ .image_ = { .max_width_ = 1, .max_height_ = 1, .max_pixels_ = 1, .max_stride_ = 1 },
    .max_input_bytes_ = 99,
    .max_output_bytes_ = 1,
    .max_metadata_bytes_ = 98,
    .max_expanded_bytes_ = 1,
    .max_workspace_bytes_ = 2,
    .max_pages_ = 1,
    .max_tags_ = 7,
    .max_blocks_ = 1 };
  auto const item = first(file, exact);
  std::array<std::byte, 2> scratch{};
  tiff::decoder reader;
  REQUIRE(reader.reset(item, exact, scratch).has_value());
  auto const blocked = reader.step(source, {}, 128);
  REQUIRE(blocked.has_value());
  REQUIRE(*blocked.value_if() == step_status::need_output);
  REQUIRE(reader.progress().decoded_bytes_ == 1);
  REQUIRE(reader.progress().delivered_bytes_ == 0);
  REQUIRE(reader.progress().frames_ == 0);
  tiff::index index;
  auto const check = [&](tiff::limits less) -> void {
    REQUIRE(!reader.reset(item, less, scratch).has_value());
    if (index.reset(file.size(), less).has_value()) { REQUIRE(!index.step(source, 128).has_value()); }
  };
  auto less = exact;
  --less.max_input_bytes_;
  check(less);
  less = exact;
  --less.max_output_bytes_;
  check(less);
  less = exact;
  --less.max_metadata_bytes_;
  check(less);
  less = exact;
  --less.max_expanded_bytes_;
  check(less);
  less = exact;
  --less.max_workspace_bytes_;
  check(less);
  less = exact;
  --less.max_pages_;
  check(less);
  less = exact;
  --less.max_blocks_;
  check(less);
  less = exact;
  --less.max_tags_;
  check(less);
  less = exact;
  --less.image_.max_stride_;
  check(less);
  REQUIRE(!index.reset(file.size(), { .max_pages_ = tiff::page_capacity + 1 }).has_value());
  REQUIRE(index.reset(file.size()).has_value());
  REQUIRE(index.step(source, 1).has_value());
  REQUIRE(index.cancel().has_value());
  REQUIRE(!index.step(source, 1).has_value());
  REQUIRE(index.reset(file.size()).has_value());
  REQUIRE(!index.step(source, 0).has_value());
  REQUIRE(index.reset(file.size()).has_value());
  auto const broken = [](std::uint64_t, std::span<std::byte>) noexcept -> dacoexec::read_result {
    return { .failed_ = true };
  };
  auto const failure = index.step(broken, 1);
  REQUIRE(failure.error_if() != nullptr);
  REQUIRE(failure.error_if()->code_ == errc::io_error);
  REQUIRE(reader.reset(item, exact, scratch).has_value());
  REQUIRE(!reader.step(broken, {}, 1).has_value());
}

TEST_CASE("TIFF strips and padded planar tiles preserve strided RGBA16 samples", "[tiff]")
{
  constexpr unsigned width = 17;
  constexpr unsigned height = 19;
  constexpr std::size_t row = std::size_t{ width } * 8;
  buffer pixels((row + 1) * height, std::byte{ 0xac });
  buffer expected;
  for (unsigned line = 0; line < height; ++line) {
    for (unsigned column = 0; column < row; ++column) {
      auto const sample = static_cast<std::byte>((column * 7) + (line * 13));
      expected.push_back(sample);
      pixels.at(((row + 1) * line) + column) = sample;
    }
  }
  image::view const input{
    .layout_ = { .width_ = width, .height_ = height, .order_ = image::order::rgba, .depth_ = 16, .stride_ = row + 1 },
    .pixels_ = pixels,
    .palette_ = {}
  };
  for (auto method : { tiff::compression::raw,
         tiff::compression::packbits,
         tiff::compression::lzw,
         tiff::compression::deflate,
         tiff::compression::old_deflate }) {
    for (bool const tiled : { false, true }) {
      bool const deflated = method == tiff::compression::deflate || method == tiff::compression::old_deflate;
      tiff::encode_options const options{ .order_ = tiled ? tiff::byte_order::little : tiff::byte_order::big,
        .bigtiff_ = tiled,
        .compression_ = method,
        .rows_ = tiled ? 16U : 7U,
        .tile_width_ = tiled ? 16U : 0U,
        .planar_ = tiled,
        .predictor_ = deflated || method == tiff::compression::lzw };
      auto const file = packed(input, options);
      REQUIRE(file == packed(input, options));
      auto const seen = test::observe_tiff(file, { .split_ = file.size() / 2, .quota_ = 1 });
      REQUIRE(!seen.error_);
      REQUIRE(seen.progress_.blocks_ == (tiled ? 16U : 3U));
      REQUIRE(seen.progress_.verified_bytes_ == (deflated ? expected.size() : 0U));
      REQUIRE(seen.hash_ == dacoexec::detail::support::crc32(expected));
    }
  }
}

TEST_CASE("TIFF handles packed white-zero and gray-alpha without inverting alpha", "[tiff]")
{
  for (std::uint8_t depth : std::array<std::uint8_t, 3>{ 1, 2, 4 }) {
    auto const size = ((17 * static_cast<unsigned>(depth)) + 7U) / 8U;
    buffer expected(size, std::byte{ 0xff });
    expected.back() = static_cast<std::byte>(0xffU << (8U - depth));
    auto input = gray(expected);
    input.layout_.width_ = 17;
    input.layout_.depth_ = depth;
    auto const wire = packed(
      input, { .compression_ = tiff::compression::packbits, .rows_ = 16, .tile_width_ = 16, .white_zero_ = true });
    auto const seen = test::observe_tiff(wire, { .split_ = 0, .quota_ = 1 });
    REQUIRE(!seen.error_);
    REQUIRE(seen.hash_ == dacoexec::detail::support::crc32(expected));
    collector sink;
    REQUIRE(!tiff::encode(input, sink, { .predictor_ = true }).has_value());
    REQUIRE(!tiff::encode(input, sink, { .tile_width_ = 17 }).has_value());
    REQUIRE(!tiff::encode(input, sink, { .rows_ = 0 }).has_value());
  }
  std::array const gray_alpha{ std::byte{ 0xcc }, std::byte{ 0x20 } };
  image::view const view{
    .layout_ = { .width_ = 1, .height_ = 1, .order_ = image::order::gray_alpha }, .pixels_ = gray_alpha, .palette_ = {}
  };
  auto const file = packed(view, { .white_zero_ = true });
  REQUIRE(bytes(file).last(2).front() == std::byte{ 0x33 });
  REQUIRE(file.back() == gray_alpha.back());
}

TEST_CASE("TIFF checks row packets, LZW clear and Deflate integrity before publication", "[tiff]")
{
  auto const raw = test::tiff_fixture();
  auto const sample = gray(bytes(raw).last(1));
  for (auto method : { tiff::compression::packbits, tiff::compression::lzw, tiff::compression::deflate }) {
    auto wire = packed(sample, { .compression_ = method });
    auto const body = wire.size() - (method == tiff::compression::packbits ? 2U : 4U);
    if (method == tiff::compression::deflate) {
      wire.back() ^= std::byte{ 1 };
    } else {
      wire.at(body) = std::byte{ 1 };
    }
    auto const seen = test::observe_tiff(wire, { .split_ = body, .quota_ = 1 });
    if (!seen.error_) { FAIL("Malformed TIFF payload accepted"); }
    REQUIRE(seen.bytes_ == 0);
    REQUIRE(seen.progress_.verified_bytes_ == 0);
    REQUIRE(test::check_tiff_input(wire));
    if (method == tiff::compression::deflate) {
      REQUIRE(seen.error_->code_ == errc::checksum_mismatch);
    } else {
      REQUIRE(seen.error_->bit_offset_ == body * 8);
    }
  }
}

TEST_CASE("TIFF multi-page traversal snapshots views and bounds publication", "[tiff]")
{
  std::array const pixels{ std::byte{ 0x39 }, std::byte{ 0xab } };
  std::array pages{ gray(bytes(pixels).first(1)), gray(pixels) };
  collector original;
  auto const encoded = tiff::encode(pages, original);
  REQUIRE(encoded.has_value());
  REQUIRE(encoded.value_if()->frames_ == 2);
  REQUIRE(encoded.value_if()->input_bytes_ == 3);
  auto const seen = test::observe_tiff(original.file_, { .split_ = 0, .quota_ = 1 });
  REQUIRE(!seen.error_);
  REQUIRE(seen.pages_ == 2);
  REQUIRE(seen.bytes_ == 3);
  collector sink;
  REQUIRE(!tiff::encode(pages, sink, { .limits_ = { .max_pages_ = 1 } }).has_value());
  REQUIRE(sink.file_.empty());
  auto const fail = [](bytes part) -> write_result { return { .accepted_ = part.size() - 1 }; };
  REQUIRE(!tiff::encode(pages, fail).has_value());
  std::stop_source stop;
  auto token = stop.get_token();
  auto const interrupt = [&](bytes part) -> write_result {
    static_cast<void>(stop.request_stop());
    token = {};
    return sink(part);
  };
  auto const cancelled = tiff::encode(pages, interrupt, {}, token);
  REQUIRE(cancelled.has_value());
  REQUIRE(cancelled.value_if()->status_ == dacoexec::encode_status::cancelled);
  REQUIRE(cancelled.value_if()->output_bytes_ == 8);
  REQUIRE(sink.file_.size() == 8);
  sink.file_.clear();
  auto const rebind = [&](bytes part) -> write_result {
    pages.back() = pages.front();
    return sink(part);
  };
  REQUIRE(
    tiff::encode(pages, rebind, { .limits_ = { .max_input_bytes_ = 3, .max_output_bytes_ = original.file_.size() } })
      .has_value());
  REQUIRE(sink.file_ == original.file_);
}

TEST_CASE("BigTIFF reads distant payloads and rejects overflowing field sizes", "[tiff]")
{
  std::array const pixel{ std::byte{ 0x7f } };
  auto wire = packed(gray(pixel), { .bigtiff_ = true });
  // BigTIFF header, IFD count, then six 20-byte fields. StripOffsets is LONG8.
  constexpr unsigned address = 16 + 8 + (5 * 20) + 12;
  constexpr std::uint64_t distant = 1ULL << 32U;
  auto const offset = dacoexec::detail::support::write_le(distant);
  std::ranges::copy(offset, std::span(wire).subspan(address).begin());
  memory_source const memory{ wire };
  auto const sparse = [&](std::uint64_t position, std::span<std::byte> page) noexcept -> dacoexec::read_result {
    if (position == distant) {
      page.front() = pixel.front();
      return { .count_ = 1, .final_ = true };
    }
    return memory(position, page);
  };
  tiff::index index;
  REQUIRE(index.reset(distant + 1).has_value());
  auto const next = index.step(sparse, 128);
  REQUIRE(next.has_value());
  REQUIRE(*next.value_if() == tiff::index_status::page);
  tiff::decoder reader;
  std::array<std::byte, 2> scratch{};
  std::array<std::byte, 1> output{};
  REQUIRE(reader.reset(index.current(), {}, scratch).has_value());
  REQUIRE(reader.step(sparse, output, 128).has_value());
  REQUIRE(output == pixel);
  std::ranges::fill(std::span(wire).subspan(address - 8, 8), std::byte{ 0xff });
  REQUIRE(test::observe_tiff(wire, { .split_ = 0, .quota_ = 1 }).error_);
  constexpr unsigned largest = std::numeric_limits<std::uint32_t>::max() - 15;
  collector sink;
  std::array const rgba{ std::byte{}, std::byte{}, std::byte{}, std::byte{} };
  image::view const view{
    .layout_ = { .width_ = 1, .height_ = 1, .order_ = image::order::rgba }, .pixels_ = rgba, .palette_ = {}
  };
  REQUIRE(!tiff::encode(view, sink, { .rows_ = largest, .tile_width_ = largest }).has_value());
  REQUIRE(sink.file_.empty());
}

// NOLINTEND(cppcoreguidelines-avoid-magic-numbers,readability-magic-numbers)
