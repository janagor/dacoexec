#include "archive_contract.hpp"
#include "error_test_utils.hpp"
#include "support/native_contract.hpp"
#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers.hpp>
#include <cstddef>
#include <dacoexec/context_range.hpp>
#include <dacoexec/context_range_decoder.hpp>
#include <dacoexec/detail/codec/native_archive.hpp>
#include <dacoexec/detail/context_range/archive_format.hpp>
#include <dacoexec/detail/ppm3/archive_format.hpp>
#include <dacoexec/detail/views/archive_decode.hpp>
#include <dacoexec/detail/views/archive_encode.hpp>
#include <dacoexec/error.hpp>
#include <dacoexec/ppm3.hpp>
#include <filesystem>
#include <fstream>
#include <ios>
#include <iterator>
#include <span>
#include <string>
#include <vector>

namespace {
namespace contract = dacoexec::test::archive;
using contract::bytes;
using dacoexec::exception;
using dacoexec::errc;
using dacoexec::test::error_is;

auto fixture(std::string const &name) -> bytes
{
  std::ifstream file(std::filesystem::path(DACOEXEC_FIXTURE_DIR) / "models" / (name + ".bin"), std::ios::binary);
  REQUIRE(file.is_open());
  std::vector<char> const data{ std::istreambuf_iterator<char>(file), std::istreambuf_iterator<char>() };
  auto const view = std::as_bytes(std::span(data));
  return { view.begin(), view.end() };
}

auto known_profile(std::string const &name, std::string const &profile) -> contract::known_archives
{
  bytes plain;
  std::string const pattern = "ABXCBYABZABYABXABZ";
  auto const chars = std::as_bytes(std::span(pattern));
  constexpr unsigned repetitions = 8;
  for (unsigned i = 0; i < repetitions; ++i) { plain.insert(plain.end(), chars.begin(), chars.end()); }
  auto wire = fixture(profile);
  return { .empty_ = fixture(name + "-empty"), .raw_ = fixture(name + "-raw"), .compressed_ = wire, .plain_ = plain };
}

void check_profile(auto const &api, std::string const &name, std::size_t tie, std::string const &profile)
{
  auto known = known_profile(name, profile);
  contract::check_contract(api, known);
  auto &plain = known.plain_;
  auto &wire = known.compressed_;
  bytes const run(tie, std::byte{ 'A' });
  CHECK(api.compress_(run, api.options_).at(contract::archive_header) == std::byte{});
  auto invalid = api.options_;
  contract::failing_sink sink;
  constexpr unsigned end_tag = 0xffU;
  for (auto tag : { 0U, 3U, end_tag }) {
    invalid.coder_ = static_cast<decltype(invalid.coder_)>(tag);
    CHECK_THROWS_MATCHES(api.compress_stream_(plain, sink, invalid), exception, error_is(errc::unsupported_coder));
    CHECK_THROWS_MATCHES(api.compress_(plain, invalid), exception, error_is(errc::unsupported_coder));
  }
  wire.at(wire.size() - contract::frame_header - 1) ^= std::byte{ 1 };
  CHECK_THROWS_MATCHES(api.decompress_(wire, api.limits_), exception, error_is(errc::invalid_payload));
}

void check_mixed(std::string const &first, std::string const &second, auto decode)
{
  auto mixed = fixture(first);
  auto const next = fixture(second);
  auto const reference = decode(mixed);
  mixed.resize(mixed.size() - contract::frame_header);
  mixed.insert(mixed.end(), next.begin() + contract::archive_header, next.end());
  auto expected = reference;
  expected.insert(expected.end(), reference.begin(), reference.end());
  CHECK(decode(mixed) == expected);
}
}// namespace

TEST_CASE("DCR1 verifies both frame profiles and obeys the archive contract", "[models][archive]")
{
  namespace codec = dacoexec::context_range;
  auto const check = [](codec::entropy_coder coder, std::size_t tie, std::string const &profile) {
    auto known = known_profile("context_range", profile);
    dacoexec::test::check_native_contract<codec::decoder, true>(known);
    CHECK(codec::compress(known.plain_, { .coder_ = coder }) == known.compressed_);
    bytes const run(tie, std::byte{ 'A' });
    CHECK(codec::compress(run, { .coder_ = coder }).at(contract::archive_header) == std::byte{});
    contract::failing_sink sink;
    constexpr unsigned end_tag = 0xffU;
    for (auto invalid : { 0U, 3U, end_tag }) {
      codec::stream_options options{ .coder_ = static_cast<codec::entropy_coder>(invalid) };
      CHECK_THROWS_MATCHES(codec::compress_stream(run, sink, options), exception, error_is(errc::unsupported_coder));
      CHECK_THROWS_MATCHES(codec::compress(run, options), exception, error_is(errc::unsupported_coder));
    }
    auto &wire = known.compressed_;
    wire.at(wire.size() - contract::frame_header - 1) ^= std::byte{ 1 };
    CHECK(dacoexec::test::archive_error<codec::decoder>(wire) == errc::invalid_payload);
  };
  constexpr std::size_t tie_range1 = 14;
  constexpr std::size_t tie_range2 = 15;
  check(codec::entropy_coder::range1, tie_range1, "range1");
  check(codec::entropy_coder::range2, tie_range2, "range2");
  check_mixed(
    "range1", "range2", [](auto const &wire) -> auto { return dacoexec::test::valid_archive<codec::decoder>(wire); });
}

TEST_CASE("DPC1 verifies both frame profiles and obeys the archive contract", "[models][archive]")
{
  namespace codec = dacoexec::ppm3;
  using format = dacoexec::detail::ppm3::stream_format;
  auto const facade = [](codec::entropy_coder coder) -> auto {
    return contract::facade{ .options_ = codec::stream_options{ .coder_ = coder },
      .limits_ = codec::decode_options{},
      .compress_ = [](auto &source, auto options) -> auto { return codec::compress(source, options); },
      .decompress_ = [](auto &source, auto options) -> auto { return codec::decompress(source, options); },
      .compress_stream_ = [](auto &source, auto &&sink, auto options) -> auto {
        return codec::compress_stream(source, sink, options);
      },
      .decompress_stream_ = [](auto &source, auto &&sink, auto options) -> auto {
        return codec::decompress_stream(source, sink, options);
      },
      .encode_ = [](codec::stream_options options) -> auto {
        return dacoexec::detail::views::archive_encode_closure<format>{ { .block_size_ = options.block_size_,
          .kind_ = static_cast<dacoexec::detail::codec::native_kind>(options.coder_) } };
      },
      .decode_ = [](codec::decode_options options) -> auto {
        return dacoexec::detail::views::archive_decode_closure<format>{ { .max_frame_size_ = options.max_frame_size_,
          .max_output_bytes_ = options.max_output_bytes_ } };
      } };
  };
  constexpr std::size_t tie_ppm = 6;
  check_profile(facade(codec::entropy_coder::ppm_c), "ppm3", tie_ppm, "ppm-c");
  check_profile(facade(codec::entropy_coder::ppm_d), "ppm3", tie_ppm, "ppm-d");
  check_mixed("ppm-c", "ppm-d", [](auto const &wire) -> auto { return codec::decompress(wire); });
}
