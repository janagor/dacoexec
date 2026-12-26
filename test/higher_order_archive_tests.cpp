#include "archive_contract.hpp"
#include "support/encode_cases.hpp"
#include "support/host_io.hpp"
#include "support/native_contract.hpp"
#include "support/native_encode.hpp"
#include <catch2/catch_test_macros.hpp>
#include <cstddef>
#include <dacoexec/context_range.hpp>
#include <dacoexec/context_range_decoder.hpp>
#include <dacoexec/errc.hpp>
#include <dacoexec/ppm3.hpp>
#include <dacoexec/ppm3_decoder.hpp>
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
using dacoexec::errc;

auto fixture(std::string const &name) -> bytes
{
  std::ifstream file(std::filesystem::path(DACOEXEC_FIXTURE_DIR) / "models" / (name + ".bin"), std::ios::binary);
  REQUIRE(file.is_open());
  std::vector<char> const data{ std::istreambuf_iterator<char>(file), std::istreambuf_iterator<char>() };
  auto const view = std::as_bytes(std::span(data));
  return { view.begin(), view.end() };
}

struct profile_files
{
  std::string family_;
  std::string profile_;
};

auto known_profile(profile_files const &names) -> contract::known_archives
{
  bytes plain;
  std::string const pattern = "ABXCBYABZABYABXABZ";
  auto const chars = std::as_bytes(std::span(pattern));
  constexpr unsigned repetitions = 8;
  for (unsigned i = 0; i < repetitions; ++i) { plain.insert(plain.end(), chars.begin(), chars.end()); }
  auto wire = fixture(names.profile_);
  return { .empty_ = fixture(names.family_ + "-empty"),
    .raw_ = fixture(names.family_ + "-raw"),
    .compressed_ = wire,
    .plain_ = plain };
}

template<class Decoder, class Options>
void check_profile(std::string const &family, auto coder, std::size_t tie, std::string const &profile)
{
  auto known = known_profile({ .family_ = family, .profile_ = profile });
  dacoexec::test::check_native_contract<Decoder, true>(known);
  Options options{ .coder_ = coder };
  dacoexec::test::check_native_writer<Decoder>(known, options);
  bytes const run(tie, std::byte{ 'A' });
  CHECK(dacoexec::test::encode_bytes(run, options).at(contract::archive_header) == std::byte{});
  constexpr unsigned end_tag = 0xffU;
  for (auto invalid : { 0U, 3U, end_tag }) {
    options.coder_ = static_cast<decltype(coder)>(invalid);
    dacoexec::test::page_source source{ .remaining_ = run };
    dacoexec::test::bounded_sink sink{ .storage_ = {} };
    auto const status = encode(source, sink, options);
    REQUIRE(status.error_if());
    CHECK(status.error_if()->code_ == errc::unsupported_coder);
    CHECK(source.calls_ == 0);
    CHECK(sink.accepted_ == 0);
  }
  auto &wire = known.compressed_;
  wire.at(wire.size() - contract::frame_header - 1) ^= std::byte{ 1 };
  CHECK(dacoexec::test::archive_error<Decoder>(wire) == errc::invalid_payload);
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
  constexpr std::size_t tie_range1 = 14;
  constexpr std::size_t tie_range2 = 15;
  check_profile<codec::decoder, codec::encode_options>(
    "context_range", codec::entropy_coder::range1, tie_range1, "range1");
  check_profile<codec::decoder, codec::encode_options>(
    "context_range", codec::entropy_coder::range2, tie_range2, "range2");
  check_mixed(
    "range1", "range2", [](auto const &wire) -> auto { return dacoexec::test::valid_archive<codec::decoder>(wire); });
}

TEST_CASE("DPC1 verifies both frame profiles and obeys the archive contract", "[models][archive]")
{
  namespace codec = dacoexec::ppm3;
  constexpr std::size_t tie_ppm = 6;
  check_profile<codec::decoder, codec::encode_options>("ppm3", codec::entropy_coder::ppm_c, tie_ppm, "ppm-c");
  check_profile<codec::decoder, codec::encode_options>("ppm3", codec::entropy_coder::ppm_d, tie_ppm, "ppm-d");
  check_mixed(
    "ppm-c", "ppm-d", [](auto const &wire) -> auto { return dacoexec::test::valid_archive<codec::decoder>(wire); });
}
