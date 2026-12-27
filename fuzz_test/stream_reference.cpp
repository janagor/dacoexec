// Host-only transport for the Python corpus comparison, one bounded input per run.
#include "../test/support/stream_schedules.hpp"
#include <array>
#include <cstddef>
#include <cstdio>
#include <dacoexec/decoder.hpp>
#include <dacoexec/deflate/decoder.hpp>
#include <dacoexec/errc.hpp>
#include <dacoexec/fse/decoder.hpp>
#include <dacoexec/gzip/decoder.hpp>
#include <dacoexec/huffman/decoder.hpp>
#include <dacoexec/result.hpp>
#include <dacoexec/zlib/decoder.hpp>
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

template<class Decoder, std::size_t output_limit> auto replay_archive(std::span<std::byte const> wire) -> int
{
  Decoder decoder;
  std::array<std::byte, Decoder::workspace_size(limit)> scratch{};
  std::array<std::byte, output_limit> plain{};
  if (!decoder.reset({ .max_frame_size_ = limit, .max_output_bytes_ = output_limit }, scratch).has_value()) {
    return 1;
  }
  auto const status = decoder.step(wire, true, plain, 4 * limit);
  if (auto const *value = status.value_if(); value != nullptr && *value != dacoexec::step_status::done) { return 1; }
  auto const count = decoder.progress().written_;
  if (std::fwrite(plain.data(), 1, count, stdout) != count) { return 1; }
  return status.has_value() ? 0 : 2;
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
  if (format == "huffman_decoder") { return replay_archive<dacoexec::huffman::decoder, limit>(wire); }
  if (format == "fse_decoder") { return replay_archive<dacoexec::fse::decoder, limit>(wire); }
  if (format == "frame_parser") { return replay_archive<dacoexec::huffman::decoder, 4 * limit>(wire); }
  if (format == "inflate") { return replay<dacoexec::deflate::decoder>(wire); }
  if (format == "zlib") { return replay<dacoexec::zlib::decoder>(wire); }
  if (format == "gzip") { return replay<dacoexec::gzip::decoder>(wire); }
  return 1;
}
