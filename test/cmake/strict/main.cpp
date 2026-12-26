#include "../../support/archive_schedules.hpp"
#include "../../support/brotli_schedules.hpp"
#include "../../support/flac_schedules.hpp"
#include "../../support/gif_schedules.hpp"
#include "../../support/lz_schedules.hpp"
#include "../../support/lzma2_schedules.hpp"
#include "../../support/lzma_schedules.hpp"
#include "../../support/png_schedules.hpp"
#include "../../support/qoi_schedules.hpp"
#include "../../support/seven_zip_schedules.hpp"
#include "../../support/stream_schedules.hpp"
#include "../../support/tar_schedules.hpp"
#include "../../support/tiff_schedules.hpp"
#include "../../support/utility_schedules.hpp"
#include "../../support/xz_schedules.hpp"
#include "../../support/zip_schedules.hpp"
#include "../../support/zstd_schedules.hpp"
#include "brotli_cases.hpp"
#include "bzip2_cases.hpp"
#include "flac_cases.hpp"
#include "gif_cases.hpp"
#include "huffman_cases.hpp"
#include "lz_cases.hpp"
#include "lzma2_cases.hpp"
#include "lzma_cases.hpp"
#include "native_probes.hpp"
#include "png_cases.hpp"
#include "qoi_cases.hpp"
#include "rle_cases.hpp"
#include "seven_zip_cases.hpp"
#include "stream_cases.hpp"
#include "tar_cases.hpp"
#include "tiff_cases.hpp"
#include "trace_cases.hpp"
#include "utility_cases.hpp"
#include "xz_cases.hpp"
#include "zip_cases.hpp"
#include "zstd_cases.hpp"
#include <array>
#include <concepts>
#include <cstddef>
#include <dacoexec/adaptive_huffman_decoder.hpp>
#include <dacoexec/ans_decoder.hpp>
#include <dacoexec/arithmetic_decoder.hpp>
#include <dacoexec/bwt_rle_decoder.hpp>
#include <dacoexec/context_range_decoder.hpp>
#include <dacoexec/decoder.hpp>
#include <dacoexec/deflate_decoder.hpp>
#include <dacoexec/errc.hpp>
#include <dacoexec/fse_decoder.hpp>
#include <dacoexec/gzip_decoder.hpp>
#include <dacoexec/huffman_decoder.hpp>
#include <dacoexec/lz77_decoder.hpp>
#include <dacoexec/lz78_decoder.hpp>
#include <dacoexec/lzss_decoder.hpp>
#include <dacoexec/lzw_decoder.hpp>
#include <dacoexec/ppm3_decoder.hpp>
#include <dacoexec/ppm_decoder.hpp>
#include <dacoexec/result.hpp>
#include <dacoexec/rle_decoder.hpp>
#include <dacoexec/zlib_decoder.hpp>
#include <fstream>
#include <ios>
#include <span>
#include <string_view>

#if defined(DACOEXEC_TEST_NO_EXCEPTIONS) && defined(__cpp_exceptions)
#error "Expected exception-disabled compilation"
#endif

namespace {
// A mutable lvalue prefers this constructor over the trivial const copy.
// The result must use the nonthrowing copy checked by result_value.
struct mutable_copy
{
  int value_ = 1;
  constexpr mutable_copy() = default;

  // This overload must also apply to implicit by-value parameter copies.
  // cppcheck-suppress noExplicitConstructor
  template<std::same_as<mutable_copy> T> explicit(false) constexpr mutable_copy(T &other) : value_(-other.value_) {}
};

static_assert(dacoexec::result_value<mutable_copy>);
static_assert([]() -> bool {
  mutable_copy value;
  auto const stored = dacoexec::result<mutable_copy>::success(value);
  return mutable_copy{ value }.value_ == -1 && stored.has_value() && stored.value_if()->value_ == value.value_;
}());

auto check_seed(std::string_view codec, std::span<std::byte const> bytes) -> bool
{
  namespace test = dacoexec::test;
  if (codec == "numeric_layout") { return test::check_numeric_layout(bytes); }
  if (codec == "packing") { return test::check_packing(bytes); }
  if (codec == "timeseries") { return test::check_timeseries(bytes); }
  if (codec == "integer") { return test::check_integer(bytes); }
  if (codec == "bwt_inverse") { return test::check_bwt_inverse(bytes); }
  if (codec == "bzip2") { return test::check_bzip2(bytes); }
  if (codec == "lz4") { return test::check_lz4(bytes); }
  if (codec == "lz4_frame") { return test::check_lz4_frame(bytes); }
  if (codec == "snappy") { return test::check_snappy(bytes); }
  if (codec == "snappy_frame") { return test::check_snappy_frame(bytes); }
  if (codec == "lzf") { return test::check_lzf(bytes); }
  if (codec == "inflate") { return test::check_stream<dacoexec::deflate::decoder>(bytes); }
  if (codec == "zlib") { return test::check_stream<dacoexec::zlib::decoder>(bytes); }
  if (codec == "gzip") { return test::check_stream<dacoexec::gzip::decoder>(bytes); }
  if (codec == "adaptive_huffman") { return test::check_archive_input<dacoexec::adaptive_huffman::decoder>(bytes); }
  if (codec == "lz77") { return test::check_archive_input<dacoexec::lz77::decoder>(bytes); }
  if (codec == "lzss") { return test::check_archive_input<dacoexec::lzss::decoder>(bytes); }
  if (codec == "lz78") { return test::check_archive_input<dacoexec::lz78::decoder>(bytes); }
  if (codec == "lzw") { return test::check_archive_input<dacoexec::lzw::decoder>(bytes); }
  if (codec == "bwt_rle") { return test::check_archive_input<dacoexec::bwt_rle::decoder>(bytes); }
  if (codec == "context_range") { return test::check_archive_input<dacoexec::context_range::decoder>(bytes); }
  if (codec == "ppm") { return test::check_archive_input<dacoexec::ppm::decoder>(bytes); }
  if (codec == "ppm3") { return test::check_archive_input<dacoexec::ppm3::decoder>(bytes); }
  if (codec == "fse") { return test::check_archive_input<dacoexec::fse::decoder>(bytes); }
  if (codec == "arithmetic") { return test::check_archive_input<dacoexec::arithmetic::decoder>(bytes); }
  if (codec == "ans") { return test::check_archive_input<dacoexec::ans::decoder>(bytes); }
  if (codec == "huffman") { return test::check_archive_input<dacoexec::huffman::decoder>(bytes); }
  if (codec == "png") { return test::check_png_input(bytes); }
  if (codec == "seven_zip") { return test::check_seven_zip_input(bytes); }
  if (codec == "tiff") { return test::check_tiff_input(bytes); }
  if (codec == "tar") { return test::check_tar_input(bytes); }
  if (codec == "zstd") { return test::check_zstd_input(bytes); }
  if (codec == "lzma") { return test::check_lzma_input(bytes); }
  if (codec == "lzma2") { return test::check_lzma2_input(bytes); }
  if (codec == "brotli") { return test::check_brotli_input(bytes); }
  if (codec == "flac") { return test::check_flac_input(bytes); }
  if (codec == "xz") { return test::check_xz_input(bytes); }
  if (codec == "gif") { return test::check_gif_input(bytes); }
  if (codec == "qoi") { return test::check_qoi_input(bytes); }
  if (codec == "zip") { return test::check_zip_input(bytes); }
  if (codec == "frame_parser") {
    return test::check_archive_input<dacoexec::huffman::decoder, 4 * test::schedule_limit>(bytes);
  }
  return codec == "rle" && test::check_archive_input<dacoexec::rle::decoder>(bytes);
}
}// namespace

auto main(int argc, char **argv) -> int
{
  namespace test = dacoexec::test;
  using dacoexec::step_status;
  using dacoexec::result;
  using dacoexec::errc;
  using dacoexec::field;
  constexpr int open_failed = 21;
  constexpr int invalid_file = 22;
  constexpr int schedule_failed = 23;
  auto const arguments = std::span(argv, static_cast<std::size_t>(argc));
  if (argc == 2) { return invalid_file; }
  auto const codec = argc > 1 ? std::string_view(arguments.subspan(1).front()) : std::string_view{};
  for (auto const *path : arguments.subspan(argc > 1 ? 2 : 1)) {
    std::ifstream file(path, std::ios::binary);
    if (!file) { return open_failed; }
    std::array<char, test::schedule_limit + 1> wire{};
    file.read(wire.data(), static_cast<std::streamsize>(wire.size()));
    if (!file.eof() || file.bad()) { return invalid_file; }
    auto const bytes = std::as_bytes(std::span(wire).first(static_cast<std::size_t>(file.gcount())));
    if (!check_seed(codec, bytes)) { return schedule_failed; }
  }
  auto const ready = result<step_status>::success(step_status::need_input);
  if (!ready.has_value() || *ready.value_if() != step_status::need_input) { return 1; }
  auto const invalid = result<void>::fail({ errc::truncated_input, field::input, 0 });
  auto const *error = invalid.error_if();
  if (error == nullptr || error->code_ != errc::truncated_input || !error->has_offset_ || error->bit_offset_ != 0) {
    return 2;
  }
  if (auto const code = test::recovery_checks()) { return code; }
  if (auto const code = test::utility_checks()) { return code; }
  if (auto const code = test::bzip2_checks()) { return code; }
  if (auto const code = test::lz4_checks()) { return code; }
  if (auto const code = test::snappy_checks()) { return code; }
  if (auto const code = test::lzf_checks()) { return code; }
  if (auto const code = test::native_checks()) { return code; }
  if (auto const code = test::huffman_checks()) { return code; }
  if (auto const code = test::png_checks()) { return code; }
  if (auto const code = test::seven_zip_checks()) { return code; }
  if (auto const code = test::tiff_checks()) { return code; }
  if (auto const code = test::tar_checks()) { return code; }
  if (auto const code = test::zstd_checks()) { return code; }
  if (auto const code = test::lzma_checks()) { return code; }
  if (auto const code = test::lzma2_checks()) { return code; }
  if (auto const code = test::brotli_checks()) { return code; }
  if (auto const code = test::flac_checks()) { return code; }
  if (auto const code = test::xz_checks()) { return code; }
  if (auto const code = test::gif_checks()) { return code; }
  if (auto const code = test::qoi_checks()) { return code; }
  if (auto const code = test::zip_checks()) { return code; }
  if (auto const code = test::deflate_checks()) { return code; }
  if (auto const code = test::zlib_checks()) { return code; }
  if (auto const code = test::gzip_checks()) { return code; }
  if (auto const code = test::trace_checks()) { return code; }
  return test::fragmentation_checks();
}
