#include "cmake/strict/png_cases.hpp"
#include "support/png_schedules.hpp"
#include <algorithm>
#include <array>
#include <catch2/catch_test_macros.hpp>
#include <cstddef>
#include <cstdint>
#include <dacoexec/decoder.hpp>
#include <dacoexec/detail/png/raster.hpp>
#include <dacoexec/detail/support/big_endian.hpp>
#include <dacoexec/detail/support/crc32.hpp>
#include <dacoexec/encoder.hpp>
#include <dacoexec/errc.hpp>
#include <dacoexec/png.hpp>
#include <dacoexec/result.hpp>
#include <limits>
#include <span>
#include <stop_token>
#include <vector>

namespace {
namespace detail = dacoexec::detail;
namespace png = dacoexec::png;
namespace image = dacoexec::image;
namespace test = dacoexec::test;
using dacoexec::step_status;
using dacoexec::errc;
using dacoexec::encode_status;
using dacoexec::write_result;
using bytes = std::span<std::byte const>;

struct collector
{
  std::vector<std::byte> wire_;

  auto operator()(bytes part) -> write_result
  {
    wire_.insert(wire_.end(), part.begin(), part.end());
    return { .accepted_ = part.size() };
  }
};
}// namespace

// NOLINTBEGIN(cppcoreguidelines-avoid-magic-numbers,readability-magic-numbers) PNG field offsets and exact budget
// boundaries.
TEST_CASE("PNG row geometry rejects invalid strides and arithmetic overflow", "[png]")
{
  using image::order;
  REQUIRE_FALSE(image::measure({}).has_value());
  REQUIRE_FALSE(image::measure({ 2, 1, order::rgba, 4 }).has_value());
  REQUIRE_FALSE(image::measure({ 2, 1, order::indexed, 16 }).has_value());
  REQUIRE_FALSE(image::measure({ 2, 1, order::rgba, 16, 15 }).has_value());
  auto const overflow = image::measure({ .width_ = 1,
    .height_ = 2,
    .order_ = order::gray,
    .depth_ = 8,
    .stride_ = std::numeric_limits<std::size_t>::max() });
  REQUIRE(overflow.error_if());
  REQUIRE(overflow.error_if()->code_ == errc::numeric_overflow);
  auto const packed = image::measure({ .width_ = 5, .height_ = 2, .order_ = order::gray, .depth_ = 2, .stride_ = 4 },
    { .max_width_ = 5, .max_height_ = 2, .max_pixels_ = 10, .max_stride_ = 4 });
  REQUIRE(packed.has_value());
  CHECK(packed.value_if()->row_bytes_ == 2);
  CHECK(packed.value_if()->extent_ == 6);
  for (auto const limits : { image::limits{ .max_width_ = 4, .max_height_ = 2, .max_pixels_ = 10, .max_stride_ = 4 },
         image::limits{ .max_width_ = 5, .max_height_ = 1, .max_pixels_ = 10, .max_stride_ = 4 },
         image::limits{ .max_width_ = 5, .max_height_ = 2, .max_pixels_ = 9, .max_stride_ = 4 },
         image::limits{ .max_width_ = 5, .max_height_ = 2, .max_pixels_ = 10, .max_stride_ = 3 } }) {
    REQUIRE_FALSE(image::measure({ 5, 2, order::gray, 2, 4 }, limits).has_value());
  }
}

TEST_CASE("PNG verifies after EOF for every input split and rejects each truncation", "[png]")
{
  REQUIRE(test::png_checks() == 0);
  auto fixture = test::png_fixture();
  for (std::size_t cut = 0; cut < fixture.size(); ++cut) {
    auto const result = test::observe_png(bytes(fixture).first(cut), { .quota_ = 1, .page_ = 1, .split_ = cut });
    REQUIRE(result.error_);
    if (result.error_) {
      REQUIRE(result.error_->has_offset_);
      REQUIRE(result.error_->bit_offset_ == cut * 8ULL);
    }
    REQUIRE(result.verified_ == 0);
  }
  std::uint32_t seed = 0xA56F3119U;
  for (bool const damaged : { false, true }) {
    if (damaged) { fixture.at(56) ^= std::byte{ 1 }; }
    auto const expected = test::observe_png(fixture, { .quota_ = 512, .page_ = 16, .split_ = fixture.size() });
    REQUIRE(expected.error_.has_value() == damaged);
    REQUIRE(expected.verified_ == (damaged ? 0U : 3U));
    if (expected.error_) {
      REQUIRE(expected.error_->code_ == errc::checksum_mismatch);
      REQUIRE(expected.error_->bit_offset_ == 53ULL * 8);
    }
    for (std::size_t split = 0; split <= fixture.size(); ++split) {
      seed = (seed * 1664525U) + 1013904223U;
      REQUIRE(test::observe_png(fixture, { .quota_ = 1, .page_ = 1, .split_ = split }) == expected);
      REQUIRE(test::observe_png(fixture, { .quota_ = 1 + (seed % 31), .page_ = 1 + (seed % 5), .split_ = split })
              == expected);
    }
  }
}

TEST_CASE("PNG framing errors identify the offending field across every split", "[png]")
{
  using dacoexec::field;
  auto const check = [](std::size_t changed, dacoexec::failure const &expected) -> void {
    auto fixture = test::png_fixture();
    fixture.at(changed) ^= std::byte{ 0x80 };
    if (changed < png::header_bytes) {
      auto const header = png::inspect(fixture);
      REQUIRE(header.error_if());
      REQUIRE(*header.error_if() == expected);
    }
    for (std::size_t split = 0; split <= fixture.size(); ++split) {
      auto const result = test::observe_png(fixture, { .quota_ = 1, .page_ = 1, .split_ = split });
      REQUIRE(result.error_ == expected);
      REQUIRE(result.verified_ == 0);
    }
  };
  check(5, { errc::invalid_archive, field::signature, 0 });
  check(11, { errc::invalid_archive, field::payload_size, 8ULL * 8 });
  check(13, { errc::invalid_archive, field::frame_tag, 12ULL * 8 });
  check(31, { errc::checksum_mismatch, field::checksum, 29ULL * 8 });
  check(33, { errc::invalid_archive, field::payload_size, 33ULL * 8 });
  check(39, { errc::invalid_archive, field::frame_tag, 37ULL * 8 });
  check(56, { errc::checksum_mismatch, field::checksum, 53ULL * 8 });
  check(67, { errc::checksum_mismatch, field::checksum, 65ULL * 8 });
}

TEST_CASE("PNG reconstructed rows and Adam7 canvas precede output delivery", "[png]")
{
  std::array<std::byte, 6> pixels{};
  image::view const rgb{ .layout_ = { .width_ = 1, .height_ = 2 }, .pixels_ = pixels, .palette_ = {} };
  png::decoder decoder;
  std::array<std::byte, 13> memory{};
  for (bool const interlaced : { false, true }) {
    collector sink;
    png::encode_options options{};
    options.interlaced_ = interlaced;
    REQUIRE(png::encode(rgb, sink, options).has_value());
    REQUIRE(decoder.reset({}, memory).has_value());
    auto pending = bytes(sink.wire_);
    auto const reconstructed = interlaced ? 6U : 3U;
    std::array<std::byte, 6> output{};
    for (std::size_t delivered = 0; delivered < 2; ++delivered) {
      auto const pause = decoder.step(pending, true, std::span(output).first(delivered), 4096);
      REQUIRE(pause.has_value());
      REQUIRE(*pause.value_if() == step_status::need_output);
      auto const progress = decoder.progress();
      REQUIRE(progress.decoded_bytes_ == reconstructed);
      REQUIRE(progress.delivered_bytes_ == delivered);
      REQUIRE(progress.verified_bytes_ == 0);
      pending = pending.subspan(progress.consumed_);
    }
    REQUIRE(decoder.step(pending, true, std::span(output).subspan(1), 4096).has_value());
    REQUIRE(decoder.progress().complete_);
    REQUIRE(decoder.progress().decoded_bytes_ == pixels.size());
    REQUIRE(decoder.progress().verified_bytes_ == pixels.size());
  }
}

TEST_CASE("PNG enforces independent container, image, chunk and scratch budgets", "[png]")
{
  auto const fixture = test::png_fixture();
  png::decoder decoder;
  std::array<std::byte, 7> scratch{};
  std::array<std::byte, 3> output{};
  auto decode = [&](png::limits const &limits, std::size_t size = 7) -> dacoexec::result<step_status> {
    REQUIRE(decoder.reset(limits, std::span(scratch).first(size)).has_value());
    return decoder.step(fixture, true, output, 512);
  };
  png::limits const exact{ .max_input_bytes_ = fixture.size(),
    .max_output_bytes_ = 3,
    .max_metadata_bytes_ = 0,
    .max_chunks_ = 3,
    .max_workspace_bytes_ = 7 };
  REQUIRE(decode(exact).has_value());
  REQUIRE(decoder.progress().complete_);
  REQUIRE_FALSE(decode(exact, 6).has_value());
  for (auto const member :
    { &png::limits::max_input_bytes_, &png::limits::max_output_bytes_, &png::limits::max_chunks_ }) {
    auto less = exact;
    --(less.*member);
    REQUIRE_FALSE(decode(less).has_value());
    less.*member = 0;
    REQUIRE_FALSE(decode(less).has_value());
  }
  REQUIRE_FALSE(decode({ .max_workspace_bytes_ = 6 }).has_value());
  REQUIRE_FALSE(decode({ .max_workspace_bytes_ = 0 }).has_value());
  REQUIRE(decoder.reset(exact, scratch).has_value());
  REQUIRE_FALSE(decoder.step(fixture, true, output, 0).has_value());
  REQUIRE(decoder.reset(exact, scratch).has_value());
  auto const blocked = decoder.step(fixture, true, {}, 512);
  REQUIRE(blocked.has_value());
  REQUIRE(*blocked.value_if() == step_status::need_output);
  auto const rest = bytes(fixture).subspan(decoder.progress().consumed_);
  REQUIRE(decoder.step(rest, true, output, 512).has_value());
  REQUIRE(decoder.progress().complete_);
  REQUIRE(decoder.reset(exact, scratch).has_value());
  REQUIRE(decoder.step(fixture, false, output, 512).has_value());
  REQUIRE(decoder.progress().verified_bytes_ == 0);
  REQUIRE(decoder.progress().delivered_bytes_ == 3);
  REQUIRE(decoder.cancel().has_value());
  REQUIRE_FALSE(decoder.step({}, true, {}, 1).has_value());
  REQUIRE(decode(exact).has_value());
}

TEST_CASE("PNG distinguishes nested Adler failures from chunk checksums and skipped metadata", "[png]")
{
  auto fixture = test::png_fixture();
  png::decoder decoder;
  std::array<std::byte, 7> scratch{};
  std::array<std::byte, 3> output{};
  auto const prefix = bytes(fixture).first(33);
  std::vector<std::byte> decorated(prefix.begin(), prefix.end());
  auto const append = [&](bytes data) -> void { decorated.insert(decorated.end(), data.begin(), data.end()); };
  constexpr std::uint32_t size = 8193;
  append(detail::support::write_be(size));
  append(detail::support::write_be(0x76704167U));// private ancillary vpAg
  decorated.resize(decorated.size() + size, std::byte{ 0xAC });
  append(detail::support::write_be(detail::support::crc32(bytes(decorated).subspan(37))));
  append(bytes(fixture).subspan(33));
  for (auto const limit : { size - 1, size }) {
    REQUIRE(decoder.reset({ .max_metadata_bytes_ = limit }, scratch).has_value());
    auto const result = decoder.step(decorated, true, output, 512);
    REQUIRE(result.has_value() == (limit == size));
    REQUIRE(decoder.progress().complete_ == (limit == size));
  }
  fixture.at(52) ^= std::byte{ 1 };
  auto const crc = detail::support::crc32(bytes(fixture).subspan(37, 16));
  std::ranges::copy(detail::support::write_be(crc), std::span(fixture).subspan(53).begin());
  REQUIRE(decoder.reset({}, scratch).has_value());
  auto const result = decoder.step(fixture, true, output, 512);
  REQUIRE(result.error_if());
  CHECK(result.error_if()->code_ == errc::checksum_mismatch);
  CHECK(!result.error_if()->has_offset_);
  auto const child = decoder.zlib_error();
  if (child) {
    REQUIRE(child->code_ == errc::checksum_mismatch);
  } else {
    FAIL("missing child error");
  }
  CHECK(decoder.progress().verified_bytes_ == 0);
  REQUIRE(decoder.reset({}, scratch).has_value());
  CHECK(!decoder.zlib_error());
}

TEST_CASE("PNG round trips packed palette alpha and RGB keys through padded rows and small IDATs", "[png]")
{
  std::array const colors{ image::rgba8{ .red_ = 1, .green_ = 2, .blue_ = 3, .alpha_ = 7 },
    image::rgba8{ .red_ = 4, .green_ = 5, .blue_ = 6 } };
  std::array const pixels{ std::byte{ 0xA2 }, std::byte{ 0xAC }, std::byte{ 0x7B } };
  png::decoder reader;
  std::array<std::byte, 16> scratch{};
  std::array<std::byte, 3> output{};
  for (bool const interlaced : { false, true }) {
    collector sink;
    png::encode_options options{};
    options.idat_bytes_ = 1;
    options.interlaced_ = interlaced;
    options.limits_.max_metadata_bytes_ = 7;
    options.limits_.max_workspace_bytes_ = 5;
    image::view const indexed{
      .layout_ = { .width_ = 8, .height_ = 2, .order_ = image::order::indexed, .depth_ = 1, .stride_ = 2 },
      .pixels_ = pixels,
      .palette_ = colors
    };
    auto const encoded = png::encode(indexed, sink, options);
    REQUIRE(encoded.has_value());
    REQUIRE(encoded.value_if()->input_bytes_ == 2);
    scratch.fill(std::byte{ 0xAC });
    REQUIRE(reader.reset({}, scratch).has_value());
    REQUIRE(reader.step(sink.wire_, true, output, 4096).has_value());
    REQUIRE(reader.progress().complete_);
    REQUIRE(std::ranges::equal(reader.palette(), colors));
    CHECK(output.front() == pixels.front());
    CHECK(output.at(1) == pixels.back());
    CHECK(reader.info().interlaced_ == interlaced);
    auto invalid = indexed;
    invalid.palette_ = invalid.palette_.first(1);
    REQUIRE_FALSE(png::encode(invalid, sink, options).has_value());
    options.limits_.max_metadata_bytes_ = 6;
    REQUIRE_FALSE(png::encode(indexed, sink, options).has_value());
    options.limits_.max_workspace_bytes_ = 11;
    options.transparency_ = png::transparent_sample{ .red_or_gray_ = 1, .green_ = 2, .blue_ = 3 };
    sink.wire_.clear();
    image::view const rgb{ .layout_ = { .width_ = 1, .height_ = 1 }, .pixels_ = pixels, .palette_ = {} };
    REQUIRE(png::encode(rgb, sink, options).has_value());
    REQUIRE(reader.reset({}, scratch).has_value());
    REQUIRE(reader.step(sink.wire_, true, output, 4096).has_value());
    REQUIRE(reader.progress().complete_);
    CHECK(reader.palette().empty());
    CHECK(reader.transparency_key() == options.transparency_);
    CHECK(output == pixels);
    options.limits_.max_workspace_bytes_ = 10;
    REQUIRE_FALSE(png::encode(rgb, sink, options).has_value());
  }
}

TEST_CASE("PNG writer keeps the validated raster when the sink selects the next image", "[png]")
{
  std::array const pixels{ std::byte{ 1 }, std::byte{ 0 }, std::byte{ 0 }, std::byte{ 1 } };
  std::array const colors{ image::rgba8{ .red_ = 33 }, image::rgba8{ .blue_ = 42, .alpha_ = 17 } };
  std::array const shorter{ std::byte{ 0 } };
  std::array const next_colors{ image::rgba8{ .green_ = 55 } };
  image::layout const layout{ .width_ = 2, .height_ = 2, .order_ = image::order::indexed };
  image::view selected{ .layout_ = layout, .pixels_ = pixels, .palette_ = colors };
  collector sink;
  auto accept = [&](bytes part) -> write_result {
    if (sink.wire_.empty()) {
      selected = { .layout_ = { .width_ = 1, .height_ = 1, .order_ = image::order::indexed },
        .pixels_ = shorter,
        .palette_ = next_colors };
    }
    return sink(part);
  };
  auto const encoded = png::encode(selected, accept);
  REQUIRE(selected.pixels_.size() == shorter.size());
  REQUIRE(encoded.has_value());
  REQUIRE(encoded.value_if()->status_ == encode_status::complete);
  REQUIRE(encoded.value_if()->input_bytes_ == pixels.size());
  png::decoder decoder;
  std::array<std::byte, 5> scratch{};
  std::array<std::byte, 4> output{};
  REQUIRE(decoder.reset({}, scratch).has_value());
  REQUIRE(decoder.step(sink.wire_, true, output, 4096).has_value());
  REQUIRE(decoder.progress().complete_);
  REQUIRE(decoder.info().layout_ == layout);
  REQUIRE(std::ranges::equal(decoder.palette(), colors));
  REQUIRE(output == pixels);
}

TEST_CASE("PNG writer checks output size, cancellation and failing sinks", "[png]")
{
  std::array<std::byte, 3> pixels{};
  image::view const rgb{ .layout_ = { .width_ = 1, .height_ = 1 }, .pixels_ = pixels, .palette_ = {} };
  png::encode_options options{};
  collector sink;
  REQUIRE(png::encode(rgb, sink, options).has_value());
  options.limits_.max_output_bytes_ = sink.wire_.size();
  REQUIRE(png::encode(rgb, sink, options).has_value());
  --options.limits_.max_output_bytes_;
  REQUIRE_FALSE(png::encode(rgb, sink, options).has_value());
  auto broken = [](
                  bytes part) -> write_result { return write_result{ .accepted_ = part.size() / 2, .failed_ = true }; };
  REQUIRE_FALSE(png::encode(rgb, broken).has_value());
  std::stop_source stop;
  auto cancel = [&](bytes part) -> write_result {
    stop.request_stop();
    return write_result{ .accepted_ = part.size() };
  };
  auto const result = png::encode(rgb, cancel, {}, stop.get_token());
  REQUIRE(result.has_value());
  REQUIRE(result.value_if()->status_ == encode_status::cancelled);
  REQUIRE(result.value_if()->frames_ == 0);
}

TEST_CASE("PNG cancellation reports consumed pixels and the exact accepted IDAT prefix", "[png]")
{
  // 33-byte header, two complete one-byte IDATs for CMF and FLG, then
  // the length and type of the first IDAT containing DEFLATE data.
  constexpr std::size_t stop_at = 33 + (2 * 13) + 8;
  std::array<std::byte, 7> pixels{};
  auto const check = [&](bool interlaced, std::uint32_t height) -> void {
    image::view const rgb{
      .layout_ = { .width_ = 1, .height_ = height, .stride_ = 4 }, .pixels_ = pixels, .palette_ = {}
    };
    png::encode_options options{};
    options.idat_bytes_ = 1;
    options.interlaced_ = interlaced;
    collector complete;
    REQUIRE(png::encode(rgb, complete, options).has_value());
    collector accepted;
    std::stop_source stop;
    auto cancel = [&](bytes part) -> write_result {
      auto const sent = accepted(part);
      if (accepted.wire_.size() == stop_at) { stop.request_stop(); }
      return sent;
    };
    auto const result = png::encode(rgb, cancel, options, stop.get_token());
    REQUIRE(result.has_value());
    REQUIRE(result.value_if()->status_ == encode_status::cancelled);
    REQUIRE(result.value_if()->input_bytes_ == 3ULL * height);
    REQUIRE(result.value_if()->output_bytes_ == stop_at);
    REQUIRE(std::ranges::equal(accepted.wire_, bytes(complete.wire_).first(stop_at)));
  };
  check(false, 1);
  check(false, 2);
  check(true, 1);
  check(true, 2);
}

// NOLINTEND(cppcoreguidelines-avoid-magic-numbers,readability-magic-numbers)
