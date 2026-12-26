#include "../decoder_driver.hpp"
#include "../decoder_storage.hpp"
#include "../encoder_driver.hpp"
#include "gif.hpp"
#include "png.hpp"
#include "qoi.hpp"
#include "seven_zip.hpp"
#include "tar.hpp"
#include "temporary_output.hpp"
#include "tiff.hpp"
#include "zip.hpp"
#include <CLI/CLI.hpp>
#include <dacoexec/adaptive_huffman.hpp>
#include <dacoexec/adaptive_huffman_decoder.hpp>
#include <dacoexec/ans.hpp>
#include <dacoexec/ans_decoder.hpp>
#include <dacoexec/arithmetic.hpp>
#include <dacoexec/arithmetic_decoder.hpp>
#include <dacoexec/brotli.hpp>
#include <dacoexec/bwt_rle.hpp>
#include <dacoexec/bwt_rle_decoder.hpp>
#include <dacoexec/bzip2.hpp>
#include <dacoexec/context_range.hpp>
#include <dacoexec/context_range_decoder.hpp>
#include <dacoexec/decoder.hpp>
#include <dacoexec/deflate.hpp>
#include <dacoexec/deflate_decoder.hpp>
#include <dacoexec/detail/adaptive_huffman/input_frame.hpp>
#include <dacoexec/detail/ans/input_frame.hpp>
#include <dacoexec/detail/arithmetic/input_frame.hpp>
#include <dacoexec/detail/bwt_rle/input_frame.hpp>
#include <dacoexec/detail/context_range/input_frame.hpp>
#include <dacoexec/detail/fse/input_frame.hpp>
#include <dacoexec/detail/lz4/output_stream.hpp>
#include <dacoexec/detail/lz77/input_frame.hpp>
#include <dacoexec/detail/lz78/input_frame.hpp>
#include <dacoexec/detail/lzss/input_frame.hpp>
#include <dacoexec/detail/lzw/input_frame.hpp>
#include <dacoexec/detail/ppm/input_frame.hpp>
#include <dacoexec/detail/ppm3/input_frame.hpp>
#include <dacoexec/detail/rle/encode.hpp>
#include <dacoexec/errc.hpp>
#include <dacoexec/error.hpp>
#include <dacoexec/flac.hpp>
#include <dacoexec/fse.hpp>
#include <dacoexec/fse_decoder.hpp>
#include <dacoexec/gzip.hpp>
#include <dacoexec/gzip_decoder.hpp>
#include <dacoexec/huffman.hpp>
#include <dacoexec/huffman_decoder.hpp>
#include <dacoexec/lz4.hpp>
#include <dacoexec/lz77.hpp>
#include <dacoexec/lz77_decoder.hpp>
#include <dacoexec/lz78.hpp>
#include <dacoexec/lz78_decoder.hpp>
#include <dacoexec/lzma.hpp>
#include <dacoexec/lzma2.hpp>
#include <dacoexec/lzss.hpp>
#include <dacoexec/lzss_decoder.hpp>
#include <dacoexec/lzw.hpp>
#include <dacoexec/lzw_decoder.hpp>
#include <dacoexec/pcm.hpp>
#include <dacoexec/ppm.hpp>
#include <dacoexec/ppm3.hpp>
#include <dacoexec/ppm3_decoder.hpp>
#include <dacoexec/ppm_decoder.hpp>
#include <dacoexec/result.hpp>
#include <dacoexec/rle.hpp>
#include <dacoexec/rle_decoder.hpp>
#include <dacoexec/snappy.hpp>
#include <dacoexec/xz.hpp>
#include <dacoexec/zlib.hpp>
#include <dacoexec/zlib_decoder.hpp>
#include <dacoexec/zstd.hpp>
#include <functional>
#include <span>

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <exception>
#include <filesystem>
#include <fstream>
#include <ios>
#include <iostream>
#include <iterator>
#include <limits>
#include <optional>
#include <ranges>
#include <string>
#include <string_view>

namespace {
namespace fs = std::filesystem;

// Bulk reads preserve I/O failures rather than reducing them to iterator EOF.
class file_bytes : public std::ranges::view_interface<file_bytes>
{
public:
  explicit file_bytes(std::istream &stream) : stream_(&stream) {}

  class iterator
  {
  public:
    using iterator_concept = std::input_iterator_tag;
    using iterator_category = std::input_iterator_tag;
    using value_type = char;
    using difference_type = std::ptrdiff_t;

    explicit iterator(file_bytes *source) : source_(source) {}

    auto operator*() const -> char { return source_->buffer_.at(source_->position_); }

    auto operator++() -> iterator &
    {
      if (++source_->position_ == source_->size_) { source_->fill(); }
      return *this;
    }

    auto operator++(int) -> void { ++*this; }

    auto operator==([[maybe_unused]] std::default_sentinel_t sentinel) const -> bool { return source_->finished_; }

  private:
    file_bytes *source_;
  };

  // Detection peeks into the first buffered page. All readers start at byte zero.
  auto prefix() -> std::span<std::byte const>
  {
    static_cast<void>(begin());
    return std::as_bytes(std::span(buffer_).first(size_));
  }

  auto begin() -> iterator
  {
    if (!started_) {
      started_ = true;
      fill();
    }
    return iterator{ this };
  }

  [[nodiscard]] static auto end() noexcept -> std::default_sentinel_t { return {}; }

private:
  auto fill() -> void
  {
    position_ = 0;
    size_ = 0;
    if (finished_) { return; }
    try {
      if (!stream_->eof()) {
        stream_->read(buffer_.data(), static_cast<std::streamsize>(buffer_.size()));
        if (stream_->bad() || (stream_->fail() && !stream_->eof())) {
          throw std::ios_base::failure("Input read failed");
        }
        size_ = static_cast<std::size_t>(stream_->gcount());
      }
      finished_ = size_ == 0;
    } catch (...) {
      finished_ = true;
      throw;
    }
  }

  static constexpr std::size_t buffer_size = 64U << 10U;
  std::istream *stream_;
  std::array<char, buffer_size> buffer_{};
  std::size_t position_ = 0;
  std::size_t size_ = 0;
  bool started_ = false;
  bool finished_ = false;
};

struct process_options
{
  std::string input_name_;
  std::string output_name_;
  bool force_;
  bool compress_;
  std::string format_;
  std::string algorithm_;
  std::size_t block_size_;
  std::size_t level_;
  std::uint64_t output_limit_;
  unsigned table_log_;
  dacoexec::pcm::layout pcm_;
};

auto ans_coder(std::string_view algorithm) -> std::optional<dacoexec::ans::entropy_coder>
{
  using coder = dacoexec::ans::entropy_coder;
  if (algorithm == "rans") { return coder::rans; }
  if (algorithm == "rans4") { return coder::rans4; }
  if (algorithm == "tans") { return coder::tans; }
  return std::nullopt;
}

auto compress_native(process_options const &options,
  dacoexec::client::encode_reader<file_bytes> &reader,
  dacoexec::cli::temporary_output &output) -> dacoexec::result<void>
{
  if (auto const selected = ans_coder(options.algorithm_)) {
    return dacoexec::client::require_complete(dacoexec::ans::encode(
      reader, output, { .block_size_ = options.block_size_, .coder_ = *selected, .table_log_ = options.table_log_ }));
  } else if (options.algorithm_ == "rle") {
    return dacoexec::client::require_complete(
      dacoexec::rle::encode(reader, output, { .block_size_ = options.block_size_ }));
  } else if (options.algorithm_ == "lz77") {
    return dacoexec::client::require_complete(
      dacoexec::lz77::encode(reader, output, { .block_size_ = options.block_size_ }));
  } else if (options.algorithm_ == "lzss") {
    return dacoexec::client::require_complete(
      dacoexec::lzss::encode(reader, output, { .block_size_ = options.block_size_ }));
  } else if (options.algorithm_ == "adaptive-huffman") {
    return dacoexec::client::require_complete(
      dacoexec::adaptive_huffman::encode(reader, output, { .block_size_ = options.block_size_ }));
  } else if (options.algorithm_ == "lz78") {
    return dacoexec::client::require_complete(
      dacoexec::lz78::encode(reader, output, { .block_size_ = options.block_size_ }));
  } else if (options.algorithm_ == "lzw") {
    return dacoexec::client::require_complete(
      dacoexec::lzw::encode(reader, output, { .block_size_ = options.block_size_ }));
  } else if (options.algorithm_ == "bwt-rle") {
    return dacoexec::client::require_complete(
      dacoexec::bwt_rle::encode(reader, output, { .block_size_ = options.block_size_ }));
  } else if (options.algorithm_ == "ppm") {
    return dacoexec::client::require_complete(
      dacoexec::ppm::encode(reader, output, { .block_size_ = options.block_size_ }));
  } else if (options.algorithm_ == "range1") {
    return dacoexec::client::require_complete(dacoexec::context_range::encode(reader,
      output,
      { .block_size_ = options.block_size_, .coder_ = dacoexec::context_range::entropy_coder::range1 }));
  } else if (options.algorithm_ == "range2") {
    return dacoexec::client::require_complete(dacoexec::context_range::encode(reader,
      output,
      { .block_size_ = options.block_size_, .coder_ = dacoexec::context_range::entropy_coder::range2 }));
  } else if (options.algorithm_ == "ppm-c") {
    return dacoexec::client::require_complete(dacoexec::ppm3::encode(
      reader, output, { .block_size_ = options.block_size_, .coder_ = dacoexec::ppm3::entropy_coder::ppm_c }));
  } else if (options.algorithm_ == "ppm-d") {
    return dacoexec::client::require_complete(dacoexec::ppm3::encode(
      reader, output, { .block_size_ = options.block_size_, .coder_ = dacoexec::ppm3::entropy_coder::ppm_d }));
  } else if (options.algorithm_ == "fse") {
    return dacoexec::client::require_complete(
      dacoexec::fse::encode(reader, output, { .block_size_ = options.block_size_ }));
  } else if (options.algorithm_ == "arithmetic") {
    return dacoexec::client::require_complete(
      dacoexec::arithmetic::encode(reader, output, { .block_size_ = options.block_size_ }));
  } else {
    return dacoexec::client::require_complete(
      dacoexec::huffman::encode(reader, output, { .block_size_ = options.block_size_ }));
  }
}

auto compress_file(process_options const &options, file_bytes &source, dacoexec::cli::temporary_output &output)
  -> dacoexec::result<void>
{
  dacoexec::client::encode_reader reader(source);
  if (options.algorithm_ == "lzma" || options.algorithm_ == "lzma-raw") {
    return dacoexec::client::require_complete(dacoexec::lzma::encode(
      reader, output, { .block_size_ = options.block_size_, .raw_ = options.algorithm_ == "lzma-raw" }));
  } else if (options.algorithm_ == "flac") {
    return dacoexec::client::require_complete(
      dacoexec::flac::encode(reader, output, { .block_size_ = options.block_size_, .format_ = options.pcm_ }));
  } else if (options.algorithm_ == "brotli") {
    return dacoexec::client::require_complete(
      dacoexec::brotli::encode(reader, output, { .block_size_ = options.block_size_ }));
  } else if (options.algorithm_ == "lzma2") {
    return dacoexec::client::require_complete(
      dacoexec::lzma2::encode(reader, output, { .block_size_ = options.block_size_ }));
  } else if (options.algorithm_ == "xz") {
    return dacoexec::client::require_complete(
      dacoexec::xz::encode(reader, output, { .block_size_ = options.block_size_ }));
  } else if (options.algorithm_ == "zstd") {
    return dacoexec::client::require_complete(
      dacoexec::zstd::encode(reader, output, { .block_size_ = options.block_size_ }));
  } else if (options.algorithm_ == "lz4") {
    return dacoexec::client::require_complete(
      dacoexec::lz4::encode(reader, output, { .block_size_ = options.block_size_ }));
  } else if (options.algorithm_ == "snappy") {
    return dacoexec::client::require_complete(
      dacoexec::snappy::encode(reader, output, { .block_size_ = options.block_size_ }));
  } else if (options.algorithm_ == "bzip2") {
    return dacoexec::client::require_complete(dacoexec::bzip2::encode(reader, output, { .level_ = options.level_ }));
  } else if (options.algorithm_ == "gzip") {
    return dacoexec::client::require_complete(
      dacoexec::gzip::encode(reader, output, { .block_size_ = options.block_size_ }));
  } else if (options.algorithm_ == "zlib") {
    return dacoexec::client::require_complete(
      dacoexec::zlib::encode(reader, output, { .block_size_ = options.block_size_ }));
  } else if (options.algorithm_ == "deflate") {
    return dacoexec::client::require_complete(
      dacoexec::deflate::encode(reader, output, { .block_size_ = options.block_size_ }));
  }
  return compress_native(options, reader, output);
}

auto report(dacoexec::failure const &error, std::string_view context = {}) -> int
{
  auto const code = dacoexec::make_error_code(error);
  std::cerr << "dacoexec [" << code.category().name() << ':' << code.value() << "]: ";
  if (!context.empty()) { std::cerr << context << ": "; }
  std::cerr << code.message();
  if (error.has_offset_) { std::cerr << " at bit " << error.bit_offset_; }
  std::cerr << '\n';
  return 1;
}

auto invalid_argument(std::string_view context) -> int
{ return report({ dacoexec::errc::invalid_argument, dacoexec::field::limits }, context); }

auto read_magic(file_bytes &source) -> auto
{
  return [prefix = source.prefix()](auto const &header) -> bool {
    return prefix.size() >= header.size() && std::ranges::equal(prefix.first(header.size()), header);
  };
}

template<class Decoder, class Configure = std::identity>
auto decode_stream(file_bytes &source,
  dacoexec::cli::temporary_output &output,
  std::uint64_t limit,
  Configure configure = {}) -> dacoexec::result<void>
{
  auto const read = [&](Decoder &decoder, dacoexec::result<void> reset) -> dacoexec::result<void> {
    if (!reset.has_value()) { return reset; }
    dacoexec::client::range_reader pages(source);
    auto const status = dacoexec::client::drive(decoder, pages, output);
    if (auto const *error = status.error_if()) { return dacoexec::result<void>::fail(*error); }
    if (*status.value_if() != dacoexec::step_status::done) {
      return dacoexec::result<void>::fail({ dacoexec::errc::invalid_state, dacoexec::field::session });
    }
    return dacoexec::result<void>::success();
  };
  if constexpr (requires { Decoder::workspace_size(1); }) {
    typename Decoder::limits_type const limits{ .max_output_bytes_ = limit };
    // Bound N and P independently of the output cap. Expanded compressed
    // frames may need more input than their declared plaintext length.
    dacoexec::client::decoder_storage storage;
    auto const scratch = storage.acquire(Decoder::workspace_size(limits.max_frame_size_));
    Decoder decoder;
    return read(decoder, decoder.reset(limits, scratch));
  } else if constexpr (requires { Decoder::workspace_size(); }) {
    auto const limits = configure(typename Decoder::limits_type{ .max_output_bytes_ = limit });
    dacoexec::client::decoder_storage storage;
    Decoder decoder;
    return read(decoder, decoder.reset(limits, storage.acquire(Decoder::workspace_size(limits))));
  } else {
    Decoder decoder;
    return read(decoder, decoder.reset({ .max_output_bytes_ = limit }));
  }
}

auto decode_native(file_bytes &source, dacoexec::cli::temporary_output &output, std::uint64_t limit)
  -> dacoexec::result<void>
{
  auto const matches = read_magic(source);
  if (matches(dacoexec::detail::lz77::signature)) {
    return decode_stream<dacoexec::lz77::decoder>(source, output, limit);
  }
  if (matches(dacoexec::detail::lzss::signature)) {
    return decode_stream<dacoexec::lzss::decoder>(source, output, limit);
  }
  if (matches(dacoexec::detail::adaptive_huffman::signature)) {
    return decode_stream<dacoexec::adaptive_huffman::decoder>(source, output, limit);
  }
  if (matches(dacoexec::detail::lz78::signature)) {
    return decode_stream<dacoexec::lz78::decoder>(source, output, limit);
  }
  if (matches(dacoexec::detail::lzw::signature)) {
    return decode_stream<dacoexec::lzw::decoder>(source, output, limit);
  }
  if (matches(dacoexec::detail::bwt_rle::signature)) {
    return decode_stream<dacoexec::bwt_rle::decoder>(source, output, limit);
  }
  if (matches(dacoexec::detail::ppm::signature)) {
    return decode_stream<dacoexec::ppm::decoder>(source, output, limit);
  }
  if (matches(dacoexec::detail::ppm3::signature)) {
    return decode_stream<dacoexec::ppm3::decoder>(source, output, limit);
  }
  if (matches(dacoexec::detail::context_range::signature)) {
    return decode_stream<dacoexec::context_range::decoder>(source, output, limit);
  }
  if (matches(dacoexec::detail::fse::signature)) {
    return decode_stream<dacoexec::fse::decoder>(source, output, limit);
  }
  if (matches(dacoexec::detail::rle::signature)) {
    return decode_stream<dacoexec::rle::decoder>(source, output, limit);
  }
  if (matches(dacoexec::detail::arithmetic::signature)) {
    return decode_stream<dacoexec::arithmetic::decoder>(source, output, limit);
  }
  if (matches(dacoexec::detail::ans::signature)) {
    return decode_stream<dacoexec::ans::decoder>(source, output, limit);
  }
  return decode_stream<dacoexec::huffman::decoder>(source, output, limit);
}

auto decompress_file(process_options const &options, file_bytes &source, dacoexec::cli::temporary_output &output)
  -> dacoexec::result<void>
{
  auto const limit = options.output_limit_;
  if (options.format_ == "lzma" || options.format_ == "lzma-raw") {
    return decode_stream<dacoexec::lzma::decoder>(
      source, output, limit, [&](dacoexec::lzma::limits settings) -> dacoexec::lzma::limits {
        if (options.format_ == "lzma-raw") { settings.raw_ = dacoexec::lzma::raw_stream{}; }
        return settings;
      });
  }
  if (options.format_ == "xz") { return decode_stream<dacoexec::xz::decoder>(source, output, limit); }
  if (options.format_ == "lzma2") { return decode_stream<dacoexec::lzma2::decoder>(source, output, limit); }
  if (options.format_ == "flac") { return decode_stream<dacoexec::flac::decoder>(source, output, limit); }
  if (options.format_ == "brotli") { return decode_stream<dacoexec::brotli::decoder>(source, output, limit); }
  if (options.format_ == "zstd") { return decode_stream<dacoexec::zstd::decoder>(source, output, limit); }
  if (options.format_ == "lz4") { return decode_stream<dacoexec::lz4::decoder>(source, output, limit); }
  if (options.format_ == "snappy") { return decode_stream<dacoexec::snappy::decoder>(source, output, limit); }
  if (options.format_ == "bzip2") { return decode_stream<dacoexec::bzip2::decoder>(source, output, limit); }
  if (options.format_ == "gzip") { return decode_stream<dacoexec::gzip::decoder>(source, output, limit); }
  if (options.format_ == "zlib") { return decode_stream<dacoexec::zlib::decoder>(source, output, limit); }
  if (options.format_ == "deflate") { return decode_stream<dacoexec::deflate::decoder>(source, output, limit); }
  return decode_native(source, output, limit);
}

auto configure_block_size(std::string_view algorithm, bool supplied, std::size_t &block_size) -> std::string_view
{
  auto const bounded = [&](std::size_t maximum, std::string_view message) -> std::string_view {
    if (!supplied) { block_size = maximum; }
    if (block_size == 0 || block_size > maximum) { return message; }
    return {};
  };
  if (algorithm == "snappy") {
    return bounded(dacoexec::snappy::encode_options{}.block_size_, "Invalid Snappy chunk size");
  }
  if (algorithm == "lzma" || algorithm == "lzma-raw") {
    return bounded(dacoexec::lzma::encode_options{}.block_size_, "LZMA block size must be in [1, 65536]");
  }
  if (algorithm == "flac") {
    if (!supplied) { block_size = dacoexec::flac::default_block_size; }
    if (block_size < dacoexec::flac::minimum_block || block_size > dacoexec::flac::maximum_block) {
      return "FLAC block size must be in [16, 65535] sample frames";
    }
    return {};
  }
  if (algorithm == "brotli") {
    return bounded(dacoexec::brotli::encode_options{}.block_size_, "Brotli block size must be in [1, 65536]");
  }
  if (algorithm == "lzma2") {
    return bounded(dacoexec::lzma2::encode_options{}.block_size_, "LZMA2 chunk size must be in [1, 65536]");
  }
  if (algorithm == "xz") {
    return bounded(dacoexec::xz::encode_options{}.block_size_, "XZ block size must be in [1, 1048576]");
  }
  if (algorithm == "zstd") {
    return bounded(dacoexec::zstd::encode_options{}.block_size_, "Zstandard block size must be in [1, 131072]");
  }
  if (algorithm == "lz4") {
    if (!supplied) { block_size = dacoexec::lz4::encode_options{}.block_size_; }
    if (!dacoexec::detail::lz4::checked_id(block_size).has_value()) { return "Invalid LZ4 frame block maximum"; }
  }
  if (algorithm == "deflate" || algorithm == "zlib" || algorithm == "gzip") {
    return bounded(dacoexec::deflate::encode_options{}.block_size_, "DEFLATE block size must be in [1, 65535]");
  }
  return {};
}

auto report_stream_failure(process_options const &options, dacoexec::failure const &error) -> int
{
  if (options.format_ == "flac" && error.code_ == dacoexec::errc::unsupported_coder) {
    return report(error, "FLAC requires a positive sample rate and constant channel count, rate and depth");
  }
  if (options.algorithm_ == "flac" && error.code_ == dacoexec::errc::invalid_argument) {
    return report(error, "FLAC expects complete interleaved frames of signed, sign-extended little-endian PCM");
  }
  if (options.format_ == "brotli" && error.code_ == dacoexec::errc::unsupported_coder) {
    return report(error, "Unsupported Brotli window extension");
  }
  if (options.format_ == "xz" && error.code_ == dacoexec::errc::unsupported_coder) {
    return report(error, "Unsupported XZ check or filter chain");
  }
  if ((options.format_ == "xz" || options.algorithm_ == "xz") && error.code_ == dacoexec::errc::capacity_exceeded) {
    return report(error, "XZ exceeds the CLI dictionary or block count limit");
  }
  if (options.format_ == "lzma" && error.code_ == dacoexec::errc::capacity_exceeded) {
    return report(error, "LZMA exceeds the CLI dictionary or literal context limit");
  }
  if (options.format_ == "zstd" && error.code_ == dacoexec::errc::unsupported_coder) {
    return report(error, "Zstandard external dictionaries are unsupported");
  }
  return report(error);
}

auto process(process_options const &options) -> int
{
  auto const input_path = fs::absolute(options.input_name_);
  auto const output_path = fs::absolute(options.output_name_);
  if (fs::exists(output_path)) {
    if (fs::equivalent(input_path, output_path)) { return invalid_argument("Input and output refer to the same file"); }
    if (!options.force_) { return invalid_argument("Output exists; use --force to replace it"); }
  }
  std::ifstream input(input_path, std::ios::binary);
  if (!input) { return report({ dacoexec::errc::io_error, dacoexec::field::input }, "Cannot open input file"); }
  // badbit distinguishes underlying read failures from ordinary EOF.
  input.exceptions(std::ios::badbit);
  dacoexec::cli::temporary_output output(output_path);
  file_bytes source(input);
  auto const status =
    options.compress_ ? compress_file(options, source, output) : decompress_file(options, source, output);
  if (auto const *error = status.error_if()) { return report_stream_failure(options, *error); }
  if (input.bad()) { return report({ dacoexec::errc::io_error, dacoexec::field::input }, "Input read failed"); }
  input.close();
  auto const publication = output.publish(output_path, options.force_);
  if (auto const *error = publication.error_if()) { return report(*error); }
  return 0;
}

auto report_command(dacoexec::result<void> const &status, std::string_view format, std::string_view unsupported = {})
  -> int
{
  if (auto const *error = status.error_if()) {
    auto const specific = error->code_ == dacoexec::errc::unsupported_coder && !unsupported.empty();
    return report(*error, specific ? unsupported : format);
  }
  return 0;
}
}// namespace

auto main(int argc, char **argv) -> int
try {
  CLI::App app{
    "Sequential Huffman, adaptive Huffman, ANS, arithmetic, RLE, LZ77, LZSS, LZ78, LZW, BWT-RLE, PPM, FSE, LZ4, "
    "Snappy, Zstandard, LZMA, bzip2, gzip, zlib and "
    "raw "
    "DEFLATE file compression"
  };
  app.require_subcommand(1);
  dacoexec::cli::zip_command const zip(app);
  dacoexec::cli::seven_zip_command const seven_zip(app);
  dacoexec::cli::png_command const png(app);
  dacoexec::cli::qoi_command const qoi(app);
  dacoexec::cli::gif_command const gif(app);
  dacoexec::cli::tiff_command const tiff(app);
  dacoexec::cli::tar_command const tar(app);
  std::string input;
  std::string output;
  std::string algorithm;
  std::string format;
  bool force = false;
  auto level = dacoexec::bzip2::encode_options{}.level_;
  auto table_log = dacoexec::ans::encode_options{}.table_log_;
  auto block_size = dacoexec::huffman::encode_options{}.block_size_;
  auto output_limit = std::numeric_limits<std::uint64_t>::max();
  auto *compress = app.add_subcommand("compress",
    "Compress a file to DHF1, DAH1, DAN1, DAC1, DRL1, D771, DSS1, D781, DLW1, DBR1, DPP1, DPC1, DCR1, DFE1, LZ4, "
    "Snappy, Zstandard, LZMA, LZMA2, XZ, Brotli, FLAC, bzip2, gzip, "
    "zlib or "
    "raw "
    "DEFLATE");
  compress->add_option("--algorithm", algorithm, "Compression selector (arithmetic uses static range coding)")
    ->required()
    ->check(CLI::IsMember({ "huffman",
      "rans",
      "rans4",
      "tans",
      "arithmetic",
      "rle",
      "lz77",
      "lzss",
      "adaptive-huffman",
      "lz78",
      "lzw",
      "bwt-rle",
      "ppm",
      "ppm-c",
      "ppm-d",
      "range1",
      "range2",
      "fse",
      "deflate",
      "zlib",
      "bzip2",
      "gzip",
      "zstd",
      "lzma",
      "lzma-raw",
      "lzma2",
      "brotli",
      "flac",
      "xz",
      "lz4",
      "snappy" }));
  dacoexec::pcm::layout pcm;
  auto *channels = compress->add_option("--channels", pcm.channels_, "FLAC interleaved PCM channels (default 2)")
                     ->check(CLI::Range(1U, dacoexec::pcm::maximum_channels));
  auto *rate = compress->add_option("--sample-rate", pcm.sample_rate_, "FLAC sample rate in Hz (default 44100)")
                 ->check(CLI::Range(1U, dacoexec::flac::maximum_rate));
  auto *depth =
    compress->add_option("--bits-per-sample", pcm.bits_per_sample_, "FLAC signed little-endian PCM depth (default 16)")
      ->check(CLI::Range(4U, dacoexec::pcm::maximum_depth));
  auto *level_option =
    compress->add_option("--level", level, "bzip2 block size in 100000-byte units after first RLE (1-9, default 9)")
      ->check(CLI::Range(std::size_t{ 1 }, dacoexec::bzip2::encode_options{}.level_));
  auto *table_log_option =
    compress->add_option("--table-log", table_log, "tANS precision (8-12); requires --algorithm tans");
  auto *block_size_option =
    compress
      ->add_option("--block-size",
        block_size,
        "Source bytes per block (native 1-16777216, default 1048576, DEFLATE/zlib/gzip 1-65535, default 65535, LZ4 "
        "65536 (default), 262144, 1048576 or 4194304, Snappy 1-65536, default 65536, Zstandard 1-131072, default "
        "131072), LZMA, LZMA2 and Brotli 1-65536 (default 65536), XZ 1-1048576 (default 1048576), FLAC 16-65535 sample "
        "frames (default 4096)")
      ->check(CLI::Range(std::size_t{ 1 }, dacoexec::huffman::limits{}.max_frame_size_));
  compress->add_option("input", input)->required();
  compress->add_option("output", output)->required();
  compress->add_flag("--force", force);
  auto *decompress = app.add_subcommand("decompress", "Decompress a native archive or an explicit external stream");
  decompress
    ->add_option("--format",
      format,
      "Detect native archives by default. Select deflate for raw RFC 1951, zlib for RFC 1950, gzip for RFC 1952, lz4 "
      "for LZ4 frames, zstd for Zstandard, lzma for .lzma, lzma-raw for LZMA1 (8 MiB dictionary, lc=3 lp=0 pb=2), "
      "lzma2 for raw LZMA2 (8 MiB dictionary), xz for XZ, brotli for RFC 7932, flac for native FLAC to signed "
      "little-endian PCM, bzip2 for BZh or snappy for framed "
      "Snappy")
    ->check(CLI::IsMember({ "deflate",
      "zlib",
      "gzip",
      "bzip2",
      "zstd",
      "lzma",
      "lzma-raw",
      "lzma2",
      "brotli",
      "flac",
      "xz",
      "lz4",
      "snappy" }));
  decompress->add_option("--max-output-size", output_limit);
  decompress->add_option("input", input)->required();
  decompress->add_option("output", output)->required();
  decompress->add_flag("--force", force);
  CLI11_PARSE(app, argc, argv);
  if (qoi.parsed()) { return report_command(qoi.run(), "QOI"); }
  if (tiff.parsed()) {
    return report_command(tiff.run(),
      "TIFF",
      "TIFF requires unsigned grayscale or RGB samples with raw, PackBits, LZW or Deflate compression");
  }
  if (gif.parsed()) {
    return report_command(gif.run(), "GIF", "GIF plain text rendering and user input controls are unsupported");
  }
  if (tar.parsed()) {
    return report_command(tar.run(), "TAR", "TAR supports POSIX ustar and pax regular files and directories");
  }
  if (png.parsed()) {
    return report_command(png.run(), "PNG", "PNG requires a static image with supported critical chunks");
  }
  if (seven_zip.parsed()) {
    return report_command(seven_zip.run(),
      "7z (complete single-volume archives only)",
      "7z requires unencrypted single-volume archives with Copy, LZMA or LZMA2 and supported linear filters");
  }
  if (zip.parsed()) {
    return report_command(
      zip.run(), "ZIP", "ZIP requires single-disk unencrypted Store or Deflate files and directories");
  }
  if (algorithm != "flac" && (channels->count() != 0 || rate->count() != 0 || depth->count() != 0)) {
    return invalid_argument("--channels, --sample-rate and --bits-per-sample require --algorithm flac");
  }
  if (level_option->count() != 0 && algorithm != "bzip2") {
    return invalid_argument("--level requires --algorithm bzip2");
  }
  if (block_size_option->count() != 0 && algorithm == "bzip2") {
    return invalid_argument("bzip2 uses --level instead of --block-size");
  }
  if (table_log_option->count() != 0 && algorithm != "tans") {
    return invalid_argument("--table-log requires --algorithm tans");
  }
  auto const reason = configure_block_size(algorithm, block_size_option->count() != 0, block_size);
  if (!reason.empty()) { return invalid_argument(reason); }
  return process({ .input_name_ = input,
    .output_name_ = output,
    .force_ = force,
    .compress_ = compress->parsed(),
    .format_ = format,
    .algorithm_ = algorithm,
    .block_size_ = block_size,
    .level_ = level,
    .output_limit_ = output_limit,
    .table_log_ = table_log,
    .pcm_ = pcm });
} catch (std::ios_base::failure const &error) {
  return report({ dacoexec::errc::io_error, dacoexec::field::session }, error.what());
} catch (std::exception const &error) {
  std::cerr << "dacoexec: " << error.what() << '\n';
  return 1;
} catch (...) {
  std::cerr << "dacoexec: Unknown failure\n";
  return 1;
}
