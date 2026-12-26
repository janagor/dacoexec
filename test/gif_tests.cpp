#include "cmake/strict/gif_cases.hpp"
#include "support/gif_schedules.hpp"
#include <algorithm>
#include <array>
#include <catch2/catch_test_macros.hpp>
#include <cstddef>
#include <cstdint>
#include <dacoexec/decoder.hpp>
#include <dacoexec/detail/lzw/input_dictionary.hpp>
#include <dacoexec/encoder.hpp>
#include <dacoexec/errc.hpp>
#include <dacoexec/gif.hpp>
#include <dacoexec/gif_decoder.hpp>
#include <dacoexec/image.hpp>
#include <dacoexec/result.hpp>
#include <initializer_list>
#include <limits>
#include <optional>
#include <span>
#include <stop_token>
#include <vector>

namespace {
namespace gif = dacoexec::gif;
namespace image = dacoexec::image;
namespace test = dacoexec::test;
using dacoexec::errc;
using dacoexec::failure;
using dacoexec::field;
using bytes = std::span<std::byte const>;
using buffer = std::vector<std::byte>;
using dacoexec::write_result;

// NOLINTBEGIN(cppcoreguidelines-avoid-magic-numbers,readability-magic-numbers) GIF wire offsets, vectors and exact
// budgets.
constexpr auto black = image::rgba8{};
constexpr auto red = image::rgba8{ .red_ = 255 };
constexpr auto green = image::rgba8{ .green_ = 255 };
constexpr auto blue = image::rgba8{ .blue_ = 255 };
constexpr auto clear = image::rgba8{ .alpha_ = 0 };
constexpr std::array colors{ black, red, green, blue };

auto raster(bytes input, std::span<image::rgba8 const> palette = {}) -> image::view
{
  return {
    .layout_ = { .width_ = static_cast<std::uint32_t>(input.size()), .height_ = 1, .order_ = image::order::indexed },
    .pixels_ = input,
    .palette_ = palette
  };
}

struct sink
{
  buffer data_;

  auto operator()(bytes part) -> write_result
  {
    data_.insert(data_.end(), part.begin(), part.end());
    return { .accepted_ = part.size() };
  }
};

auto check(bytes input, gif::limits limits = {}) -> std::optional<failure>
{
  std::array<std::byte, 32> canvas{};
  std::array<std::byte, 4> previous{};
  std::array<std::byte, 7> output{};
  gif::decoder decoder;
  REQUIRE(decoder.reset(limits, canvas, previous).has_value());
  for (;;) {
    auto const step = decoder.step(input, true, output, 1);
    auto const progress = decoder.progress();
    input = input.subspan(progress.consumed_);
    if (auto const *error = step.error_if()) { return *error; }
    if (progress.complete_) { return {}; }
  }
}

auto rejected(bytes input, gif::limits limits = {}) -> failure
{
  if (auto const error = check(input, limits)) { return *error; }
  FAIL("Malformed GIF was accepted");
}

TEST_CASE("GIF strict sessions accept repeated comments with fixed storage", "[gif]")
{ REQUIRE(test::gif_checks() == 0); }

TEST_CASE("LZW prefix chains distinguish reserved codes and invalidate old extensions on clear", "[gif][lzw]")
{
  dacoexec::detail::lzw::input_dictionary dictionary;
  dictionary.reset(4, 2);
  std::array<std::byte, 6> data{};
  std::size_t count{};
  REQUIRE_FALSE(dictionary.expand(4, data, count, 0).has_value());
  REQUIRE_FALSE(dictionary.expand(5, data, count, 0).has_value());
  REQUIRE_FALSE(dictionary.expand(6, data, count, 0).has_value());
  REQUIRE(dictionary.expand(3, data, count, 0).has_value());
  REQUIRE(dictionary.expand(6, data, count, 0).has_value());
  REQUIRE(dictionary.expand(7, data, count, 0).has_value());
  REQUIRE(count == 6);
  REQUIRE(std::ranges::all_of(data, [](std::byte value) -> bool { return value == std::byte{ 3 }; }));
  dictionary.reset(4, 2);
  REQUIRE(dictionary.next() == 6);
  count = 0;
  REQUIRE_FALSE(dictionary.expand(7, data, count, 0).has_value());
  REQUIRE_FALSE(dictionary.expand(6, data, count, 0).has_value());
  REQUIRE(dictionary.expand(2, data, count, 0).has_value());
  REQUIRE(dictionary.expand(6, data, count, 0).has_value());
  REQUIRE(data.at(2) == std::byte{ 2 });
}

TEST_CASE("GIF small files agree across splits, quota changes, truncation and damaged codes", "[gif]")
{
  auto file = test::gif_fixture();
  for (auto const damage : { 0U, 1U, 31U, 34U }) {
    if (damage != 0) { file.at(damage) ^= std::byte{ 0x38 }; }
    auto const expected = test::observe_gif(file, { .quota_ = 128, .page_ = 256, .split_ = file.size() });
    if (damage == 0) {
      REQUIRE_FALSE(expected.error_);
      REQUIRE(expected.verified_ == 4);
      REQUIRE(expected.consumed_ == file.size());
    } else {
      auto const error = rejected(file);
      REQUIRE(error.has_offset_);
      REQUIRE(error.bit_offset_ == (damage == 1 ? 0U : damage == 31 ? 251U : 272U));
      REQUIRE(expected.verified_ == 0);
    }
    for (std::size_t split = 0; split <= file.size(); ++split) {
      auto const observed = test::observe_gif(file, { .quota_ = 1, .page_ = 1, .split_ = split });
      REQUIRE(observed == expected);
    }
    if (damage != 0) { file.at(damage) ^= std::byte{ 0x38 }; }
  }
  for (std::size_t length = 0; length < file.size(); ++length) {
    auto const error = rejected(bytes(file).first(length));
    REQUIRE(error.code_ == errc::truncated_input);
    REQUIRE(error.bit_offset_ == length * 8ULL);
  }
}

TEST_CASE("GIF backpressure retains a full canvas until delivery and verification follows EOF", "[gif]")
{
  auto const file = test::gif_fixture();
  auto pending = bytes(file);
  gif::decoder decoder;
  std::array<std::byte, 4> canvas{};
  std::array<std::byte, 4> output{};
  REQUIRE_FALSE(decoder.step(file, true, output, 1).has_value());
  REQUIRE(decoder.reset({}, canvas).has_value());
  REQUIRE_FALSE(decoder.step(file, true, output, 0).has_value());
  REQUIRE(decoder.reset({}, canvas).has_value());
  auto const blocked = decoder.step(pending, true, {}, 128);
  REQUIRE(*blocked.value_if() == gif::status::need_output);
  REQUIRE(decoder.progress().reserved_bytes_ == 4);
  REQUIRE(decoder.progress().decoded_bytes_ == 4);
  REQUIRE(decoder.progress().delivered_bytes_ == 0);
  pending = pending.subspan(decoder.progress().consumed_);
  REQUIRE(pending.size() == 1);
  auto const partial = decoder.step(pending, true, std::span(output).first(1), 1);
  REQUIRE(*partial.value_if() == gif::status::yielded);
  REQUIRE(decoder.progress().delivered_bytes_ == 1);
  auto const shown = decoder.step(pending, true, std::span(output).subspan(1), 128);
  REQUIRE(*shown.value_if() == gif::status::frame);
  REQUIRE(decoder.progress().consumed_ == 0);
  REQUIRE(decoder.progress().frames_ == 1);
  REQUIRE(decoder.progress().verified_bytes_ == 0);
  REQUIRE(output == canvas);
  auto const done = decoder.step(pending, true, {}, 128);
  REQUIRE(*done.value_if() == gif::status::done);
  REQUIRE(decoder.progress().verified_bytes_ == 4);
  REQUIRE_FALSE(decoder.cancel().has_value());
  REQUIRE(decoder.reset({}, canvas).has_value());
  REQUIRE(decoder.step(file, true, {}, 128).has_value());
  REQUIRE_FALSE(decoder.step({}, true, {}, 1).has_value());
  REQUIRE(decoder.reset({}, canvas).has_value());
  REQUIRE(decoder.step(file, false, {}, 1).has_value());
  REQUIRE(decoder.cancel().has_value());
  REQUIRE_FALSE(decoder.step({}, true, {}, 1).has_value());
}

TEST_CASE("GIF metadata, geometry, input and canvas budgets include exact boundaries", "[gif]")
{
  auto file = test::gif_fixture();
  gif::limits const exact{ .image_ = { .max_width_ = 1, .max_height_ = 1, .max_pixels_ = 1, .max_stride_ = 4 },
    .max_input_bytes_ = 35,
    .max_output_bytes_ = 4,
    .max_metadata_bytes_ = 33,
    .max_workspace_bytes_ = 4,
    .max_frames_ = 1 };
  REQUIRE_FALSE(check(file, exact));
  REQUIRE(gif::inspect(file, exact).has_value());
  REQUIRE_FALSE(gif::inspect(file, { .max_input_bytes_ = 12 }).has_value());
  REQUIRE_FALSE(gif::inspect(file, { .max_metadata_bytes_ = 12 }).has_value());
  REQUIRE_FALSE(gif::inspect(file, { .max_output_bytes_ = 3 }).has_value());
  REQUIRE_FALSE(gif::inspect(file, { .max_frames_ = 0 }).has_value());
  for (auto member : { &gif::limits::max_input_bytes_,
         &gif::limits::max_output_bytes_,
         &gif::limits::max_metadata_bytes_,
         &gif::limits::max_frames_ }) {
    auto policy = exact;
    --(policy.*member);
    REQUIRE(check(file, policy).has_value());
    policy.*member = 0;
    REQUIRE(check(file, policy).has_value());
  }
  REQUIRE(rejected(file, { .max_workspace_bytes_ = 3 }).field_ == field::workspace);
  REQUIRE(check(file, { .image_ = { .max_stride_ = 3 } }).has_value());
  REQUIRE(check(file, { .image_ = { .max_width_ = 0 } }).has_value());
  std::ranges::fill(std::span(file).subspan(6, 4), std::byte{ 255 });
  auto const too_large = gif::inspect(file);
  REQUIRE(too_large.error_if()->code_ == errc::capacity_exceeded);
  auto const huge = gif::inspect(file, { .image_ = { .max_pixels_ = std::numeric_limits<std::uint64_t>::max() } });
  if constexpr (sizeof(std::size_t) > 4) {
    REQUIRE(huge.value_if()->canvas_bytes_ == 65535ULL * 65535 * 4);
  } else {
    REQUIRE(huge.error_if()->code_ == errc::numeric_overflow);
  }
}

TEST_CASE("GIF geometry diagnostics locate the offending 16-bit field across input splits", "[gif]")
{
  for (auto const offset : { 6U, 8U, 20U, 21U, 22U, 23U, 24U, 25U, 26U, 27U }) {
    auto file = test::gif_fixture();
    file.at(offset) ^= std::byte{ 1 };
    auto const start = offset - (offset % 2U);
    failure const expected{ errc::invalid_archive, field::plain_size, start * 8ULL };
    if (offset < gif::header_bytes) {
      auto const header = gif::inspect(file);
      REQUIRE_FALSE(header.has_value());
      REQUIRE(*header.error_if() == expected);
    }
    for (std::size_t split = 0; split <= file.size(); ++split) {
      auto const observed = test::observe_gif(file, { .quota_ = 1, .page_ = 1, .split_ = split });
      REQUIRE(observed.error_ == expected);
    }
  }
}

TEST_CASE("GIF rejects missing palettes, overlong indices and missing terminators", "[gif]")
{
  for (auto const offset : { 29U, 30U, 32U, 33U }) {
    auto file = test::gif_fixture();
    file.at(offset) ^= std::byte{ 1 };
    if (offset == 29) { file.at(offset) = std::byte{ 1 }; }
    REQUIRE(check(file).has_value());
  }
  auto file = test::gif_fixture();
  file.at(11) = std::byte{ 2 };
  REQUIRE(rejected(file).field_ == field::dictionary);
  file = test::gif_fixture();
  file.at(31) = std::byte{ 0x54 };
  REQUIRE(rejected(file).field_ == field::dictionary);
  file = test::gif_fixture();
  file.at(10) = std::byte{};
  auto const prefix = bytes(file).first(13);
  buffer absent(prefix.begin(), prefix.end());
  auto const tail = bytes(file).subspan(19);
  absent.insert(absent.end(), tail.begin(), tail.end());
  REQUIRE(rejected(absent).field_ == field::dictionary);
  file = test::gif_fixture();
  buffer trailing(file.begin(), file.end());
  trailing.push_back(std::byte{});
  REQUIRE(rejected(trailing).field_ == field::end_of_stream);
}

TEST_CASE("GIF accepts repeated clears and a next-code reference split between data sub-blocks", "[gif]")
{
  auto file = test::gif_fixture();
  file.at(6) = std::byte{ 3 };
  file.at(24) = std::byte{ 3 };
  // LSB-first codes 4,4,0,6,5. The literal crosses the first sub-block boundary.
  constexpr unsigned bits = 4U | (4U << 3U) | (6U << 9U) | (5U << 12U);
  auto const prefix = bytes(file).first(30);
  buffer split(prefix.begin(), prefix.end());
  split.insert(split.end(),
    { std::byte{ 1 },
      static_cast<std::byte>(bits & 255U),
      std::byte{ 1 },
      static_cast<std::byte>(bits >> 8U),
      std::byte{},
      std::byte{ 0x3b } });
  REQUIRE_FALSE(check(split));
  auto const expected = test::observe_gif(split, { .quota_ = 32, .page_ = 128, .split_ = split.size() });
  REQUIRE(expected.verified_ == 12);
  for (std::size_t offset = 0; offset <= split.size(); ++offset) {
    REQUIRE(test::observe_gif(split, { .quota_ = 1, .page_ = 1, .split_ = offset }) == expected);
  }
  split.at(33) = std::byte{ 0x5e };
  REQUIRE(rejected(split).bit_offset_ == 265);
}

auto animation() -> buffer
{
  std::array const baseline{ std::byte{ 1 }, std::byte{ 1 }, std::byte{ 1 } };
  std::array const single{ std::byte{ 1 } };
  std::array const pair{ std::byte{ 0 }, std::byte{ 3 } };
  std::array const local{ black, green };
  std::array const frames{ gif::frame{ .raster_ = raster(baseline),
                             .control_ = { .delay_cs_ = 1, .disposal_ = gif::disposal::keep, .transparent_ = {} } },
    gif::frame{ .raster_ = raster(single, local),
      .left_ = 1,
      .control_ = { .delay_cs_ = 2, .disposal_ = gif::disposal::previous, .transparent_ = {} } },
    gif::frame{ .raster_ = raster(pair),
      .left_ = 1,
      .control_ = { .delay_cs_ = 3, .disposal_ = gif::disposal::background, .transparent_ = 0 } },
    gif::frame{ .raster_ = raster(single, local), .control_ = { .delay_cs_ = 4, .transparent_ = {} } } };
  sink output;
  auto const result = gif::encode({ .width_ = 3, .height_ = 1, .palette_ = colors, .repeats_ = 2 }, frames, output);
  REQUIRE(result.has_value());
  REQUIRE(result.value_if()->frames_ == 4);
  REQUIRE(result.value_if()->input_bytes_ == 7);
  REQUIRE(result.value_if()->output_bytes_ == output.data_.size());
  return output.data_;
}

TEST_CASE("GIF animation restores the preceding rectangle and handles local palettes and transparency", "[gif]")
{
  auto const wire = animation();
  constexpr std::array expected{ std::array{ red, red, red },
    std::array{ red, green, red },
    std::array{ red, red, blue },
    std::array{ green, clear, clear } };
  gif::decoder decoder;
  std::array<std::byte, 12> canvas{};
  std::array<std::byte, 4> previous{};
  REQUIRE(decoder.reset({}, canvas, std::span(previous).first(3)).has_value());
  std::array<std::byte, 12> page{};
  auto const first = decoder.step(wire, true, page, 1024);
  REQUIRE(first.has_value());
  auto const partial = decoder.step(bytes(wire).subspan(decoder.progress().consumed_), true, page, 1024);
  REQUIRE(partial.error_if()->field_ == field::workspace);
  for (unsigned seed : { 0x931U, 0x3784aU, 0x67U }) {
    canvas.fill(std::byte{ 0xbe });
    previous.fill(std::byte{ 0xef });
    REQUIRE(decoder.reset({ .max_output_bytes_ = 48, .max_workspace_bytes_ = 16, .max_frames_ = 4 }, canvas, previous)
        .has_value());
    auto pending = bytes(wire);
    bool final = false;
    std::size_t count{};
    buffer output;
    for (;;) {
      seed ^= seed << 13U;
      seed ^= seed >> 17U;
      seed ^= seed << 5U;
      auto const offer = final ? pending.size() : std::min<std::size_t>(pending.size(), 1U + (seed % 7U));
      final = offer == pending.size();
      auto const step =
        decoder.step(pending.first(offer), final, std::span(page).first(seed % page.size()), 1U + (seed % 5U));
      auto const progress = decoder.progress();
      REQUIRE(step.has_value());
      pending = pending.subspan(progress.consumed_);
      auto const written = bytes(page).first(progress.written_);
      output.insert(output.end(), written.begin(), written.end());
      if (*step.value_if() == gif::status::frame) {
        auto const &pixels = expected.at(count++);
        REQUIRE(std::ranges::equal(canvas, std::as_bytes(std::span(pixels))));
        REQUIRE(std::ranges::equal(output, canvas));
        REQUIRE(decoder.current().control_.delay_cs_ == count);
        REQUIRE(progress.verified_bytes_ == 0);
        output.clear();
      }
      if (progress.complete_) {
        REQUIRE(pending.empty());
        REQUIRE(count == 4);
        REQUIRE(decoder.screen().repeats_ == 2);
        REQUIRE(progress.verified_bytes_ == 48);
        break;
      }
    }
  }
  REQUIRE(rejected(wire, { .max_frames_ = 3 }).field_ == field::frame_count);
  REQUIRE(rejected(wire, { .max_workspace_bytes_ = 15 }).field_ == field::workspace);
  REQUIRE(rejected(wire, { .max_output_bytes_ = 47 }).code_ == errc::output_limit_exceeded);
}

TEST_CASE("GIF independent extension boundaries distinguish ignored metadata and rendering controls", "[gif]")
{
  auto const single = test::gif_fixture();
  auto const prefix = bytes(single).first(19);
  auto const body = bytes(single).subspan(19);
  auto const insert = [&](std::initializer_list<unsigned> extension) -> buffer {
    buffer data(prefix.begin(), prefix.end());
    for (auto const value : extension) { data.push_back(static_cast<std::byte>(value)); }
    data.insert(data.end(), body.begin(), body.end());
    return data;
  };
  auto const comment = insert({ 0x21, 0xfe, 3, 0, 1, 2, 1, 3, 0 });
  REQUIRE_FALSE(check(comment, { .max_metadata_bytes_ = 42 }));
  REQUIRE(rejected(comment, { .max_metadata_bytes_ = 41 }).field_ == field::extra);
  REQUIRE(rejected(insert({ 0x21, 1 })).code_ == errc::unsupported_coder);
  REQUIRE(rejected(insert({ 0x21, 0xf9, 4, 2, 0, 0, 0, 0 })).code_ == errc::unsupported_coder);
  REQUIRE(rejected(insert({ 0x21, 0xf9, 4, 16, 0, 0, 0, 0 })).field_ == field::flags);
  REQUIRE(rejected(insert({ 0x21, 0xf9, 4, 1, 0, 0, 3, 0 })).field_ == field::dictionary);
  REQUIRE(rejected(insert({ 0x21, 0xff, 1, 0, 0 })).field_ == field::payload_size);
  REQUIRE(rejected(insert({ 0x21, 0xf9, 4, 0, 0, 0, 0, 0, 0x21, 0xf9, 4, 0, 0, 0, 0, 0 })).field_ == field::flags);
}

TEST_CASE("GIF indexed writer validates stride, alpha, palette and per-operation limits", "[gif]")
{
  std::array const padded{ std::byte{ 0 }, std::byte{ 1 }, std::byte{ 255 }, std::byte{ 2 }, std::byte{ 3 } };
  image::view const source{ .layout_ = { .width_ = 2, .height_ = 2, .order_ = image::order::indexed, .stride_ = 3 },
    .pixels_ = padded,
    .palette_ = colors };
  sink output;
  auto const encoded = gif::encode(source, output);
  REQUIRE(encoded.has_value());
  REQUIRE(encoded.value_if()->input_bytes_ == 4);
  REQUIRE_FALSE(check(output.data_));
  auto const size = output.data_.size();
  sink second;
  REQUIRE(gif::encode(source, second, { .limits_ = { .max_input_bytes_ = 4, .max_output_bytes_ = size } }).has_value());
  REQUIRE(second.data_ == output.data_);
  auto const short_input = gif::encode(source, second, { .limits_ = { .max_input_bytes_ = 3 } });
  REQUIRE(short_input.error_if()->code_ == errc::input_limit_exceeded);
  auto const short_output = gif::encode(source, second, { .limits_ = { .max_output_bytes_ = size - 1 } });
  REQUIRE(short_output.error_if()->code_ == errc::output_limit_exceeded);
  REQUIRE_FALSE(gif::encode(source, second, { .sub_block_bytes_ = 0 }).has_value());
  REQUIRE_FALSE(gif::encode(source, second, { .sub_block_bytes_ = 256 }).has_value());
  auto invalid = source;
  invalid.pixels_ = bytes(padded).first(4);
  REQUIRE_FALSE(gif::encode(invalid, second).has_value());
  invalid = source;
  invalid.layout_.stride_ = std::numeric_limits<std::size_t>::max();
  REQUIRE_FALSE(gif::encode(invalid, second).has_value());
  std::array const partial{ image::rgba8{ .alpha_ = 12 }, blue };
  REQUIRE_FALSE(gif::encode(raster(bytes(padded).first(2), partial), second).has_value());
  std::array const local{ gif::frame{ .raster_ = source } };
  gif::screen const invalid_global{ .width_ = 2, .height_ = 2, .palette_ = partial, .repeats_ = {} };
  REQUIRE_FALSE(gif::encode(invalid_global, local, second).has_value());
  std::array const transparent{ clear, clear };
  REQUIRE_FALSE(gif::encode(raster(bytes(padded).first(2), transparent), second).has_value());
  REQUIRE_FALSE(gif::encode(raster(padded, colors), second).has_value());
}

TEST_CASE("GIF cancellation and short writes preserve the last accepted prefix", "[gif]")
{
  buffer pixels(512, std::byte{ 1 });
  auto const source = raster(pixels, colors);
  std::size_t calls{};
  auto short_write = [&](bytes part) -> write_result {
    ++calls;
    return { .accepted_ = part.size() - 1 };
  };
  auto const failed = gif::encode(source, short_write);
  REQUIRE(failed.error_if()->code_ == errc::io_error);
  REQUIRE(calls == 1);
  std::stop_source stop;
  auto token = stop.get_token();
  sink output;
  auto cancel = [&](bytes part) -> write_result {
    auto const written = output(part);
    if (part.size() == 2) {
      stop.request_stop();
      token = {};
    }
    return written;
  };
  auto const cancelled = gif::encode(source, cancel, { .sub_block_bytes_ = 1 }, token);
  REQUIRE(cancelled.has_value());
  REQUIRE(cancelled.value_if()->status_ == dacoexec::encode_status::cancelled);
  REQUIRE(cancelled.value_if()->input_bytes_ > 0);
  REQUIRE(cancelled.value_if()->input_bytes_ < pixels.size());
  REQUIRE(cancelled.value_if()->output_bytes_ == output.data_.size());
  REQUIRE(cancelled.value_if()->frames_ == 0);
  sink complete;
  REQUIRE(gif::encode(source, complete, { .sub_block_bytes_ = 1 }).has_value());
  REQUIRE(std::ranges::equal(bytes(complete.data_).first(output.data_.size()), output.data_));
}

TEST_CASE("GIF counts the accepted image terminator and commits the trailer despite a sink stop", "[gif]")
{
  std::array const indices{ std::byte{ 1 } };
  auto const source = raster(indices, colors);
  sink complete;
  REQUIRE(gif::encode(source, complete).has_value());
  for (auto const trailer : { false, true }) {
    auto const expected = complete.data_.size() - (trailer ? 0U : 1U);
    std::stop_source stop;
    sink output;
    auto cancel = [&](bytes part) -> write_result {
      auto const written = output(part);
      if (output.data_.size() == expected) { stop.request_stop(); }
      return written;
    };
    auto const encoded = gif::encode(source, cancel, {}, stop.get_token());
    REQUIRE(stop.stop_requested());
    REQUIRE(encoded.has_value());
    auto const status = trailer ? dacoexec::encode_status::complete : dacoexec::encode_status::cancelled;
    REQUIRE(encoded.value_if()->status_ == status);
    REQUIRE(encoded.value_if()->frames_ == 1);
    REQUIRE(encoded.value_if()->output_bytes_ == expected);
    REQUIRE(std::ranges::equal(bytes(complete.data_).first(expected), output.data_));
    REQUIRE(output.data_.back() == (trailer ? std::byte{ 0x3b } : std::byte{}));
  }
}

// NOLINTEND(cppcoreguidelines-avoid-magic-numbers,readability-magic-numbers)
}// namespace
