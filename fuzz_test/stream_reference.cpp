// Host-only transport for the Python corpus comparison, one bounded input per run.
#include "../test/support/stream_schedules.hpp"
#include <array>
#include <cstddef>
#include <cstdio>
#include <dacoexec/decoder.hpp>
#include <dacoexec/deflate_decoder.hpp>
#include <dacoexec/errc.hpp>
#include <dacoexec/gzip_decoder.hpp>
#include <dacoexec/result.hpp>
#include <dacoexec/zlib_decoder.hpp>
#include <iostream>
#include <span>
#include <string_view>

namespace {
constexpr auto limit = dacoexec::test::stream_limit;

template<class Decoder> auto replay(std::span<std::byte const> wire) -> int
{
  using dacoexec::field;
  using dacoexec::errc;
  if (!dacoexec::test::check_stream<Decoder>(wire)) { return 1; }
  Decoder decoder;
  std::array<std::byte, limit> plain{};
  if (!decoder.reset({ .max_output_bytes_ = limit }).has_value()) { return 1; }
  auto const budget = static_cast<dacoexec::work_quota>(64 * (wire.size() + limit + 1));
  auto const status = decoder.step(wire, true, plain, budget);
  if (auto const *error = status.error_if()) {
    // Identify the two strict rejections that Python zlib may accept.
    if (error->code_ == errc::invalid_payload && error->field_ == field::match_length) {
      std::cout << error->bit_offset_;
      return 3;
    }
    if (error->code_ == errc::invalid_payload && error->field_ == field::match_distance) { return 4; }
    return 2;
  }
  if (*status.value_if() != dacoexec::step_status::done) { return 1; }
  auto const size = decoder.progress().written_;
  return std::fwrite(plain.data(), 1, size, stdout) == size ? 0 : 1;
}
}// namespace

auto main(int argc, char **argv) -> int
{
  if (argc != 2) { return 1; }
  auto const format = std::string_view(std::span(argv, 2).back());
  std::array<std::byte, limit + 1> bytes{};
  auto const size = std::fread(bytes.data(), 1, bytes.size(), stdin);
  if (size > limit || std::ferror(stdin) != 0) { return 1; }
  auto const wire = std::span(bytes).first(size);
  if (format == "inflate") { return replay<dacoexec::deflate::decoder>(wire); }
  if (format == "zlib") { return replay<dacoexec::zlib::decoder>(wire); }
  if (format == "gzip") { return replay<dacoexec::gzip::decoder>(wire); }
  return 1;
}
