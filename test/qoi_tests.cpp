#include "cmake/strict/qoi_cases.hpp"
#include "support/qoi_schedules.hpp"
#include <algorithm>
#include <array>
#include <catch2/catch_test_macros.hpp>
#include <cstddef>
#include <cstdint>
#include <dacoexec/decoder.hpp>
#include <dacoexec/encoder.hpp>
#include <dacoexec/errc.hpp>
#include <dacoexec/image.hpp>
#include <dacoexec/qoi.hpp>
#include <dacoexec/result.hpp>
#include <limits>
#include <span>
#include <stop_token>
#include <vector>

namespace {
namespace qoi = dacoexec::qoi;
namespace test = dacoexec::test;
namespace image = dacoexec::image;
using bytes = std::span<std::byte const>;
using dacoexec::write_result;
using dacoexec::step_status;
using dacoexec::encode_status;
using dacoexec::errc;

struct collector
{
  std::vector<std::byte> file_;

  auto operator()(bytes part) -> write_result
  {
    file_.insert(file_.end(), part.begin(), part.end());
    return { .accepted_ = part.size() };
  }
};
}// namespace

// NOLINTBEGIN(cppcoreguidelines-avoid-magic-numbers,readability-magic-numbers) Wire vectors and exact boundary cases.
TEST_CASE("QOI covers all opcode families, splits and truncations with stable positions", "[qoi]")
{
  REQUIRE(test::qoi_checks() == 0);
  auto file = test::qoi_fixture();
  for (std::size_t cut = 0; cut < file.size(); ++cut) {
    auto const seen = test::observe_qoi(bytes(file).first(cut), { .quota_ = 1, .page_ = 1, .split_ = cut });
    REQUIRE(seen.error_ == dacoexec::failure(errc::truncated_input, dacoexec::field::input, cut * 8ULL));
    REQUIRE(seen.verified_ == 0);
  }
  std::uint32_t seed = 0xE558207BU;
  for (bool const damaged : { false, true }) {
    if (damaged) { file.back() = std::byte{ 0 }; }
    auto const expected = test::observe_qoi(file, { .quota_ = 512, .page_ = 64, .split_ = file.size() });
    REQUIRE(expected.error_.has_value() == damaged);
    REQUIRE(expected.verified_ == (damaged ? 0U : 36U));
    if (expected.error_) { REQUIRE(expected.error_->bit_offset_ == 30ULL * 8); }
    for (std::size_t split = 0; split <= file.size(); ++split) {
      seed = (seed * 1664525U) + 1013904223U;
      REQUIRE(test::observe_qoi(file, { .quota_ = 1, .page_ = 1, .split_ = split }) == expected);
      REQUIRE(
        test::observe_qoi(file, { .quota_ = 1 + (seed % 17), .page_ = 1 + (seed % 11), .split_ = split }) == expected);
    }
  }
}

TEST_CASE("QOI respects image, input and requested channel output limits", "[qoi]")
{
  auto file = test::qoi_fixture();
  qoi::decoder reader;
  std::array<std::byte, 36> pixels{};
  auto const decode = [&](qoi::limits const &policy) -> dacoexec::result<step_status> {
    REQUIRE(reader.reset(policy, qoi::output::rgb).has_value());
    return reader.step(file, true, pixels, 128);
  };
  qoi::limits const exact{ .image_ = { .max_width_ = 9, .max_height_ = 1, .max_pixels_ = 9, .max_stride_ = 27 },
    .max_input_bytes_ = file.size(),
    .max_output_bytes_ = 27 };
  REQUIRE(decode(exact).has_value());
  REQUIRE(reader.progress().complete_);
  REQUIRE(reader.progress().decoded_bytes_ == 27);
  REQUIRE(reader.info().source_order_ == image::order::rgba);
  REQUIRE(reader.info().layout_.order_ == image::order::rgb);
  REQUIRE_FALSE(qoi::inspect(file, exact).has_value());
  auto less = exact;
  --less.max_input_bytes_;
  REQUIRE_FALSE(decode(less).has_value());
  less = exact;
  --less.max_output_bytes_;
  REQUIRE_FALSE(decode(less).has_value());
  less = exact;
  --less.image_.max_pixels_;
  REQUIRE_FALSE(decode(less).has_value());
  REQUIRE_FALSE(decode({ .max_input_bytes_ = 0 }).has_value());
  REQUIRE_FALSE(decode({ .max_output_bytes_ = 0 }).has_value());
  auto huge = file;
  std::ranges::fill(std::span(huge).subspan(4, 8), std::byte{ 255 });
  constexpr auto maximum = std::numeric_limits<std::uint32_t>::max();
  auto const checked = qoi::inspect(huge,
    { .image_ = {
        .max_width_ = maximum, .max_height_ = maximum, .max_pixels_ = std::numeric_limits<std::uint64_t>::max() } });
  REQUIRE(checked.error_if());
  REQUIRE(checked.error_if()->code_ == errc::numeric_overflow);
  REQUIRE(reader.reset().has_value());
  REQUIRE_FALSE(reader.step(file, true, pixels, 0).has_value());
  REQUIRE(reader.reset().has_value());
  auto const blocked = reader.step(file, true, {}, 128);
  REQUIRE(blocked.has_value());
  REQUIRE(*blocked.value_if() == step_status::need_output);
  REQUIRE(reader.progress().decoded_bytes_ == 4);
  REQUIRE(reader.progress().delivered_bytes_ == 0);
  REQUIRE(reader.cancel().has_value());
  REQUIRE_FALSE(reader.step(file, true, pixels, 64).has_value());
  REQUIRE(decode(exact).has_value());
}

TEST_CASE("QOI preserves hidden alpha and cache collisions during RGB delivery", "[qoi]")
{
  // Colors (1,2,3,4) and (65,2,3,4) share slot 14. Alternate with an
  // RGB literal that preserves alpha, then fetch the latest collision.
  auto file = test::qoi_fixture();
  file.at(7) = std::byte{ 4 };
  file.at(12) = std::byte{ 3 };
  constexpr std::array<unsigned char, 14> ops{ 0xff, 1, 2, 3, 4, 0xfe, 65, 2, 3, 0xfe, 8, 7, 6, 14 };
  std::ranges::copy(std::as_bytes(std::span(ops)), std::span(file).subspan(14).begin());
  auto const prefix = bytes(file).first(28);
  std::vector<std::byte> compact(prefix.begin(), prefix.end());
  auto const marker = bytes(file).last(8);
  compact.insert(compact.end(), marker.begin(), marker.end());
  qoi::decoder decoder;
  for (auto const mode : { qoi::output::rgb, qoi::output::rgba }) {
    REQUIRE(decoder.reset({}, mode).has_value());
    std::array<std::byte, 16> pixels{};
    REQUIRE(decoder.step(compact, true, pixels, 128).has_value());
    REQUIRE(decoder.progress().complete_);
    std::size_t const stride = mode == qoi::output::rgba ? 4U : 3U;
    REQUIRE(pixels.at(3 * stride) == std::byte{ 65 });
    if (stride == 4) { REQUIRE(pixels.back() == std::byte{ 4 }); }
  }
}

TEST_CASE("QOI reports run overflow at its tag and withheld output at a late marker failure", "[qoi]")
{
  auto file = test::qoi_fixture();
  qoi::decoder reader;
  std::array<std::byte, 36> output{};
  file.at(14) = std::byte{ 0xFD };
  REQUIRE(reader.reset().has_value());
  auto const overflow = reader.step(file, true, output, 128);
  REQUIRE(overflow.error_if());
  REQUIRE(*overflow.error_if() == dacoexec::failure(errc::invalid_payload, dacoexec::field::packet, 14ULL * 8));
  REQUIRE(reader.progress().delivered_bytes_ == 0);
  file = test::qoi_fixture();
  REQUIRE(reader.reset().has_value());
  REQUIRE(reader.step(file, false, output, 128).has_value());
  REQUIRE(reader.progress().delivered_bytes_ == output.size());
  REQUIRE(reader.progress().verified_bytes_ == 0);
  std::array const extra{ std::byte{} };
  auto const trailing = reader.step(extra, true, {}, 1);
  REQUIRE(trailing.error_if());
  REQUIRE(*trailing.error_if()
          == dacoexec::failure(errc::invalid_archive, dacoexec::field::end_of_stream, file.size() * 8ULL));
  REQUIRE(reader.progress().verified_bytes_ == 0);
  REQUIRE(reader.reset().has_value());
  REQUIRE(reader.step(file, false, output, 128).has_value());
  REQUIRE(reader.step({}, true, {}, 1).has_value());
  REQUIRE(reader.progress().complete_);
  REQUIRE(reader.progress().verified_bytes_ == output.size());
}

TEST_CASE("QOI splits long runs across padded rows and checks exact accepted limits", "[qoi]")
{
  std::array<std::byte, 193> source{};
  source.at(96) = std::byte{ 0xAC };
  image::view const raster{
    .layout_ = { .width_ = 32, .height_ = 2, .stride_ = 97 }, .pixels_ = source, .palette_ = {}
  };
  qoi::encode_options const options{ .limits_ = { .max_input_bytes_ = 192, .max_output_bytes_ = 24 },
    .colorspace_ = qoi::colorspace::linear };
  collector sink;
  auto const result = qoi::encode(raster, sink, options);
  REQUIRE(result.has_value());
  REQUIRE(result.value_if()->status_ == encode_status::complete);
  REQUIRE(result.value_if()->input_bytes_ == 192);
  REQUIRE(result.value_if()->output_bytes_ == 24);
  REQUIRE(result.value_if()->blocks_ == 2);
  REQUIRE(sink.file_.at(14) == std::byte{ 0xFD });
  REQUIRE(sink.file_.at(15) == std::byte{ 0xC1 });
  qoi::decoder reader;
  std::array<std::byte, 192> output{};
  REQUIRE(reader.reset().has_value());
  REQUIRE(reader.step(sink.file_, true, output, 256).has_value());
  REQUIRE(reader.info().colorspace_ == qoi::colorspace::linear);
  REQUIRE(reader.progress().complete_);
  REQUIRE(std::ranges::all_of(output, [](std::byte value) -> bool { return value == std::byte{}; }));
  auto less = options;
  --less.limits_.max_output_bytes_;
  REQUIRE_FALSE(qoi::encode(raster, sink, less).has_value());
  less = options;
  --less.limits_.max_input_bytes_;
  REQUIRE_FALSE(qoi::encode(raster, sink, less).has_value());
  auto short_source = raster;
  short_source.pixels_ = short_source.pixels_.first(192);
  REQUIRE_FALSE(qoi::encode(short_source, sink).has_value());
}

TEST_CASE("QOI writer reports cancellation, rebinds and failed writes", "[qoi]")
{
  std::array<std::byte, 6> pixels{};
  image::view selected{ .layout_ = { .width_ = 2, .height_ = 1 }, .pixels_ = pixels, .palette_ = {} };
  auto const saved = selected;
  collector sink;
  auto rebind = [&](bytes part) -> write_result {
    selected = {};
    return sink(part);
  };
  REQUIRE(qoi::encode(selected, rebind).has_value());
  REQUIRE(sink.file_.at(14) == std::byte{ 0xc1 });
  auto broken = [](bytes part) -> write_result { return { .accepted_ = part.size() / 2 }; };
  REQUIRE_FALSE(qoi::encode(saved, broken).has_value());
  std::stop_source stop;
  collector accepted;
  auto cancel = [&](bytes part) -> write_result {
    auto const sent = accepted(part);
    if (accepted.file_.size() > qoi::header_bytes) { stop.request_stop(); }
    return sent;
  };
  auto const result = qoi::encode(saved, cancel, {}, stop.get_token());
  REQUIRE(result.has_value());
  REQUIRE(result.value_if()->status_ == encode_status::cancelled);
  REQUIRE(result.value_if()->output_bytes_ == 15);
  REQUIRE(result.value_if()->input_bytes_ == pixels.size());
  REQUIRE(result.value_if()->frames_ == 0);
}

// NOLINTEND(cppcoreguidelines-avoid-magic-numbers,readability-magic-numbers)
