#include "../decoder_driver.hpp"
#include "../encoder_driver.hpp"
#include "temporary_output.hpp"
#include <CLI/CLI.hpp>
#include <dacoexec/adaptive_huffman.hpp>
#include <dacoexec/adaptive_huffman_decoder.hpp>
#include <dacoexec/ans.hpp>
#include <dacoexec/arithmetic.hpp>
#include <dacoexec/bwt_rle.hpp>
#include <dacoexec/bwt_rle_decoder.hpp>
#include <dacoexec/bzip2.hpp>
#include <dacoexec/context_range.hpp>
#include <dacoexec/context_range_decoder.hpp>
#include <dacoexec/deflate.hpp>
#include <dacoexec/deflate_decoder.hpp>
#include <dacoexec/detail/adaptive_huffman/input_frame.hpp>
#include <dacoexec/detail/ans/format.hpp>
#include <dacoexec/detail/arithmetic/format.hpp>
#include <dacoexec/detail/bwt_rle/input_frame.hpp>
#include <dacoexec/detail/context_range/input_frame.hpp>
#include <dacoexec/detail/deflate/encode.hpp>
#include <dacoexec/detail/fse/input_frame.hpp>
#include <dacoexec/detail/lz4/descriptor.hpp>
#include <dacoexec/detail/lz77/input_frame.hpp>
#include <dacoexec/detail/lz78/input_frame.hpp>
#include <dacoexec/detail/lzss/input_frame.hpp>
#include <dacoexec/detail/lzw/input_frame.hpp>
#include <dacoexec/detail/ppm/input_frame.hpp>
#include <dacoexec/detail/ppm3/input_frame.hpp>
#include <dacoexec/detail/rle/encode.hpp>
#include <dacoexec/detail/snappy/stream.hpp>
#include <dacoexec/detail/support/byte.hpp>
#include <dacoexec/error.hpp>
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
#include <dacoexec/lzss.hpp>
#include <dacoexec/lzss_decoder.hpp>
#include <dacoexec/lzw.hpp>
#include <dacoexec/lzw_decoder.hpp>
#include <dacoexec/ppm.hpp>
#include <dacoexec/ppm3.hpp>
#include <dacoexec/ppm3_decoder.hpp>
#include <dacoexec/ppm_decoder.hpp>
#include <dacoexec/rle.hpp>
#include <dacoexec/rle_decoder.hpp>
#include <dacoexec/snappy.hpp>
#include <dacoexec/zlib.hpp>
#include <dacoexec/zlib_decoder.hpp>
#include <span>
#include <vector>

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <exception>
#include <filesystem>
#include <fstream>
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
          throw ::dacoexec::exception(::dacoexec::errc::io_error, "Input read failed");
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
};

auto ans_coder(std::string_view algorithm) -> std::optional<dacoexec::ans::entropy_coder>
{
  using coder = dacoexec::ans::entropy_coder;
  if (algorithm == "rans") { return coder::rans; }
  if (algorithm == "rans4") { return coder::rans4; }
  if (algorithm == "tans") { return coder::tans; }
  return std::nullopt;
}

auto compress_file(process_options const &options, file_bytes &source, dacoexec::cli::temporary_output &output)
  -> dacoexec::result<void>
{
  if (auto const selected = ans_coder(options.algorithm_)) {
    static_cast<void>(dacoexec::ans::compress_stream(
      source, output, { .block_size_ = options.block_size_, .coder_ = *selected, .table_log_ = options.table_log_ }));
  } else if (options.algorithm_ == "rle") {
    dacoexec::client::encode_reader reader(source);
    return dacoexec::client::require_complete(
      dacoexec::rle::encode(reader, output, { .block_size_ = options.block_size_ }));
  } else if (options.algorithm_ == "lz77") {
    dacoexec::client::encode_reader reader(source);
    return dacoexec::client::require_complete(
      dacoexec::lz77::encode(reader, output, { .block_size_ = options.block_size_ }));
  } else if (options.algorithm_ == "lzss") {
    dacoexec::client::encode_reader reader(source);
    return dacoexec::client::require_complete(
      dacoexec::lzss::encode(reader, output, { .block_size_ = options.block_size_ }));
  } else if (options.algorithm_ == "adaptive-huffman") {
    dacoexec::client::encode_reader reader(source);
    return dacoexec::client::require_complete(
      dacoexec::adaptive_huffman::encode(reader, output, { .block_size_ = options.block_size_ }));
  } else if (options.algorithm_ == "lz78") {
    dacoexec::client::encode_reader reader(source);
    return dacoexec::client::require_complete(
      dacoexec::lz78::encode(reader, output, { .block_size_ = options.block_size_ }));
  } else if (options.algorithm_ == "lzw") {
    dacoexec::client::encode_reader reader(source);
    return dacoexec::client::require_complete(
      dacoexec::lzw::encode(reader, output, { .block_size_ = options.block_size_ }));
  } else if (options.algorithm_ == "bwt-rle") {
    dacoexec::client::encode_reader reader(source);
    return dacoexec::client::require_complete(
      dacoexec::bwt_rle::encode(reader, output, { .block_size_ = options.block_size_ }));
  } else if (options.algorithm_ == "ppm") {
    dacoexec::client::encode_reader reader(source);
    return dacoexec::client::require_complete(
      dacoexec::ppm::encode(reader, output, { .block_size_ = options.block_size_ }));
  } else if (options.algorithm_ == "range1") {
    dacoexec::client::encode_reader reader(source);
    return dacoexec::client::require_complete(dacoexec::context_range::encode(reader,
      output,
      { .block_size_ = options.block_size_, .coder_ = dacoexec::context_range::entropy_coder::range1 }));
  } else if (options.algorithm_ == "range2") {
    dacoexec::client::encode_reader reader(source);
    return dacoexec::client::require_complete(dacoexec::context_range::encode(reader,
      output,
      { .block_size_ = options.block_size_, .coder_ = dacoexec::context_range::entropy_coder::range2 }));
  } else if (options.algorithm_ == "ppm-c") {
    dacoexec::client::encode_reader reader(source);
    return dacoexec::client::require_complete(dacoexec::ppm3::encode(
      reader, output, { .block_size_ = options.block_size_, .coder_ = dacoexec::ppm3::entropy_coder::ppm_c }));
  } else if (options.algorithm_ == "ppm-d") {
    dacoexec::client::encode_reader reader(source);
    return dacoexec::client::require_complete(dacoexec::ppm3::encode(
      reader, output, { .block_size_ = options.block_size_, .coder_ = dacoexec::ppm3::entropy_coder::ppm_d }));
  } else if (options.algorithm_ == "fse") {
    dacoexec::client::encode_reader reader(source);
    return dacoexec::client::require_complete(
      dacoexec::fse::encode(reader, output, { .block_size_ = options.block_size_ }));
  } else if (options.algorithm_ == "lz4") {
    static_cast<void>(dacoexec::lz4::compress_stream(source, output, { .block_size_ = options.block_size_ }));
  } else if (options.algorithm_ == "snappy") {
    static_cast<void>(dacoexec::snappy::compress_stream(source, output, { .block_size_ = options.block_size_ }));
  } else if (options.algorithm_ == "bzip2") {
    static_cast<void>(dacoexec::bzip2::compress_stream(source, output, { .level_ = options.level_ }));
  } else if (options.algorithm_ == "gzip") {
    dacoexec::client::encode_reader reader(source);
    return dacoexec::client::require_complete(
      dacoexec::gzip::encode(reader, output, { .block_size_ = options.block_size_ }));
  } else if (options.algorithm_ == "zlib") {
    dacoexec::client::encode_reader reader(source);
    return dacoexec::client::require_complete(
      dacoexec::zlib::encode(reader, output, { .block_size_ = options.block_size_ }));
  } else if (options.algorithm_ == "deflate") {
    dacoexec::client::encode_reader reader(source);
    return dacoexec::client::require_complete(
      dacoexec::deflate::encode(reader, output, { .block_size_ = options.block_size_ }));
  } else if (options.algorithm_ == "arithmetic") {
    static_cast<void>(dacoexec::arithmetic::compress_stream(source, output, { .block_size_ = options.block_size_ }));
  } else {
    dacoexec::client::encode_reader reader(source);
    return dacoexec::client::require_complete(
      dacoexec::huffman::encode(reader, output, { .block_size_ = options.block_size_ }));
  }
  return dacoexec::result<void>::success();
}

auto validate_destination(fs::path const &input_path, fs::path const &output_path, bool force) -> void
{
  if (!fs::exists(output_path)) { return; }
  if (fs::equivalent(input_path, output_path)) {
    throw ::dacoexec::exception(::dacoexec::errc::invalid_argument, "Input and output refer to the same file");
  }
  if (!force) {
    throw ::dacoexec::exception(::dacoexec::errc::invalid_argument, "Output exists; use --force to replace it");
  }
}

auto read_magic(file_bytes &source) -> auto
{
  return [prefix = source.prefix()](auto const &header) -> bool {
    return prefix.size() >= header.size() && std::ranges::equal(prefix.first(header.size()), header);
  };
}

template<class Decoder>
auto decode_stream(file_bytes &source, dacoexec::cli::temporary_output &output, std::uint64_t limit)
  -> dacoexec::result<void>
{
  Decoder decoder;
  auto const reset = decoder.reset({ .max_output_bytes_ = limit });
  if (!reset.has_value()) { return reset; }
  dacoexec::client::range_reader pages(source);
  auto const status = dacoexec::client::drive(decoder, pages, output);
  if (auto const *error = status.error_if()) { return dacoexec::result<void>::fail(*error); }
  if (*status.value_if() != dacoexec::step_status::done) {
    return dacoexec::result<void>::fail({ dacoexec::errc::invalid_state, dacoexec::field::session });
  }
  return dacoexec::result<void>::success();
}

auto process(process_options const &options) -> dacoexec::result<void>
{
  auto const input_path = fs::absolute(options.input_name_);
  auto const output_path = fs::absolute(options.output_name_);
  validate_destination(input_path, output_path, options.force_);
  std::ifstream input(input_path, std::ios::binary);
  if (!input) { throw ::dacoexec::exception(::dacoexec::errc::io_error, "Cannot open input file"); }
  // badbit distinguishes underlying read failures from ordinary EOF.
  input.exceptions(std::ios::badbit);
  dacoexec::cli::temporary_output output(output_path);
  file_bytes source(input);
  if (options.compress_) {
    auto const status = compress_file(options, source, output);
    if (!status.has_value()) { return status; }
  } else if (options.format_ == "lz4") {
    static_cast<void>(dacoexec::lz4::decompress_stream(source, output, { .max_output_bytes_ = options.output_limit_ }));
  } else if (options.format_ == "snappy") {
    static_cast<void>(
      dacoexec::snappy::decompress_stream(source, output, { .max_output_bytes_ = options.output_limit_ }));
  } else if (options.format_ == "bzip2") {
    static_cast<void>(
      dacoexec::bzip2::decompress_stream(source, output, { .max_output_bytes_ = options.output_limit_ }));
  } else if (options.format_ == "gzip") {
    auto const status = decode_stream<dacoexec::gzip::decoder>(source, output, options.output_limit_);
    if (!status.has_value()) { return status; }
  } else if (options.format_ == "zlib") {
    auto const status = decode_stream<dacoexec::zlib::decoder>(source, output, options.output_limit_);
    if (!status.has_value()) { return status; }
  } else if (options.format_ == "deflate") {
    auto const status = decode_stream<dacoexec::deflate::decoder>(source, output, options.output_limit_);
    if (!status.has_value()) { return status; }
  } else {
    auto const matches = read_magic(source);
    auto const is_ans = matches(dacoexec::detail::ans::archive_header_bytes);
    auto const is_arithmetic = matches(dacoexec::detail::arithmetic::archive_header_bytes);
    auto const is_rle = matches(dacoexec::detail::rle::signature);
    auto const is_lz77 = matches(dacoexec::detail::lz77::signature);
    auto const is_lzss = matches(dacoexec::detail::lzss::signature);
    auto const read_archive = [&]<class Decoder>() -> dacoexec::result<void> {
      typename Decoder::limits_type const limits{ .max_output_bytes_ = options.output_limit_ };
      std::vector<std::byte> scratch(Decoder::workspace_size(limits.max_frame_size_));
      Decoder decoder;
      auto const reset = decoder.reset(limits, scratch);
      if (!reset.has_value()) { return reset; }
      dacoexec::client::range_reader pages(source);
      auto const decoded = dacoexec::client::drive(decoder, pages, output);
      if (auto const *error = decoded.error_if()) { return dacoexec::result<void>::fail(*error); }
      if (*decoded.value_if() != dacoexec::step_status::done) {
        return dacoexec::result<void>::fail({ dacoexec::errc::invalid_state, dacoexec::field::session });
      }
      return dacoexec::result<void>::success();
    };
    auto const is_adaptive_huffman = matches(dacoexec::detail::adaptive_huffman::signature);
    auto const is_lz78 = matches(dacoexec::detail::lz78::signature);
    auto const is_lzw = matches(dacoexec::detail::lzw::signature);
    auto const is_bwt_rle = matches(dacoexec::detail::bwt_rle::signature);
    auto const is_ppm = matches(dacoexec::detail::ppm::signature);
    auto const is_ppm3 = matches(dacoexec::detail::ppm3::signature);
    auto const is_context_range = matches(dacoexec::detail::context_range::signature);
    auto const is_fse = matches(dacoexec::detail::fse::signature);
    if (is_lz77) {
      auto const status = read_archive.template operator()<dacoexec::lz77::decoder>();
      if (!status.has_value()) { return status; }
    } else if (is_lzss) {
      auto const status = read_archive.template operator()<dacoexec::lzss::decoder>();
      if (!status.has_value()) { return status; }
    } else if (is_adaptive_huffman) {
      auto const status = read_archive.template operator()<dacoexec::adaptive_huffman::decoder>();
      if (!status.has_value()) { return status; }
    } else if (is_lz78) {
      auto const status = read_archive.template operator()<dacoexec::lz78::decoder>();
      if (!status.has_value()) { return status; }
    } else if (is_lzw) {
      auto const status = read_archive.template operator()<dacoexec::lzw::decoder>();
      if (!status.has_value()) { return status; }
    } else if (is_bwt_rle) {
      auto const status = read_archive.template operator()<dacoexec::bwt_rle::decoder>();
      if (!status.has_value()) { return status; }
    } else if (is_ppm) {
      auto const status = read_archive.template operator()<dacoexec::ppm::decoder>();
      if (!status.has_value()) { return status; }
    } else if (is_ppm3) {
      auto const status = read_archive.template operator()<dacoexec::ppm3::decoder>();
      if (!status.has_value()) { return status; }
    } else if (is_context_range) {
      auto const status = read_archive.template operator()<dacoexec::context_range::decoder>();
      if (!status.has_value()) { return status; }
    } else if (is_fse) {
      auto const status = read_archive.template operator()<dacoexec::fse::decoder>();
      if (!status.has_value()) { return status; }
    } else if (is_rle) {
      auto const status = read_archive.template operator()<dacoexec::rle::decoder>();
      if (!status.has_value()) { return status; }
    } else if (is_arithmetic) {
      static_cast<void>(
        dacoexec::arithmetic::decompress_stream(source, output, { .max_output_bytes_ = options.output_limit_ }));
    } else if (is_ans) {
      static_cast<void>(
        dacoexec::ans::decompress_stream(source, output, { .max_output_bytes_ = options.output_limit_ }));
    } else {
      auto const status = read_archive.template operator()<dacoexec::huffman::decoder>();
      if (!status.has_value()) { return status; }
    }
  }
  if (input.bad()) { throw ::dacoexec::exception(::dacoexec::errc::io_error, "Input read failed"); }
  output.close();
  input.close();
  output.publish(output_path, options.force_);
  return dacoexec::result<void>::success();
}
}// namespace

auto main(int argc, char **argv) -> int
try {
  CLI::App app{
    "Sequential Huffman, adaptive Huffman, ANS, arithmetic, RLE, LZ77, LZSS, LZ78, LZW, BWT-RLE, PPM, FSE, LZ4, "
    "Snappy, bzip2, gzip, zlib and "
    "raw "
    "DEFLATE file compression"
  };
  app.require_subcommand(1);
  std::string input;
  std::string output;
  std::string algorithm;
  std::string format;
  bool force = false;
  auto level = dacoexec::bzip2::stream_options{}.level_;
  auto table_log = dacoexec::ans::stream_options{}.table_log_;
  auto block_size = dacoexec::huffman::encode_options{}.block_size_;
  auto output_limit = std::numeric_limits<std::uint64_t>::max();
  auto *compress = app.add_subcommand("compress",
    "Compress a file to DHF1, DAH1, DAN1, DAC1, DRL1, D771, DSS1, D781, DLW1, DBR1, DPP1, DPC1, DCR1, DFE1, LZ4, "
    "Snappy, bzip2, gzip, "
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
      "lz4",
      "snappy" }));
  auto *level_option =
    compress->add_option("--level", level, "bzip2 block size in 100000-byte units after first RLE (1-9, default 9)")
      ->check(CLI::Range(std::size_t{ 1 }, dacoexec::bzip2::stream_options{}.level_));
  auto *table_log_option =
    compress->add_option("--table-log", table_log, "tANS precision (8-12); requires --algorithm tans");
  auto *block_size_option =
    compress
      ->add_option("--block-size",
        block_size,
        "Source bytes per block (native 1-16777216, default 1048576, DEFLATE/zlib/gzip 1-65535, default 65535, LZ4 "
        "65536 (default), 262144, 1048576 or 4194304, Snappy 1-65536, default 65536)")
      ->check(CLI::Range(std::size_t{ 1 }, dacoexec::huffman::limits{}.max_frame_size_));
  compress->add_option("input", input)->required();
  compress->add_option("output", output)->required();
  compress->add_flag("--force", force);
  auto *decompress = app.add_subcommand("decompress", "Decompress a native archive or an explicit external stream");
  decompress
    ->add_option("--format",
      format,
      "Detect native archives by default. Select deflate for raw RFC 1951, zlib for RFC 1950, gzip for RFC 1952, lz4 "
      "for LZ4 frames, bzip2 for BZh or snappy for framed Snappy")
    ->check(CLI::IsMember({ "deflate", "zlib", "gzip", "bzip2", "lz4", "snappy" }));
  decompress->add_option("--max-output-size", output_limit);
  decompress->add_option("input", input)->required();
  decompress->add_option("output", output)->required();
  decompress->add_flag("--force", force);
  CLI11_PARSE(app, argc, argv);
  if (level_option->count() != 0 && algorithm != "bzip2") {
    throw ::dacoexec::exception(::dacoexec::errc::invalid_argument, "--level requires --algorithm bzip2");
  }
  if (block_size_option->count() != 0 && algorithm == "bzip2") {
    throw ::dacoexec::exception(::dacoexec::errc::invalid_argument, "bzip2 uses --level instead of --block-size");
  }
  if (table_log_option->count() != 0 && algorithm != "tans") {
    throw ::dacoexec::exception(::dacoexec::errc::invalid_argument, "--table-log requires --algorithm tans");
  }
  if (algorithm == "snappy") {
    if (block_size_option->count() == 0) { block_size = dacoexec::snappy::stream_options{}.block_size_; }
    dacoexec::detail::snappy::validate_block_size(block_size);
  }
  if (algorithm == "lz4") {
    if (block_size_option->count() == 0) { block_size = dacoexec::lz4::stream_options{}.block_size_; }
    static_cast<void>(dacoexec::detail::lz4::block_id(block_size));
  }
  if (algorithm == "deflate" || algorithm == "zlib" || algorithm == "gzip") {
    if (block_size_option->count() == 0) { block_size = dacoexec::deflate::encode_options{}.block_size_; }
    if (block_size > dacoexec::detail::deflate::max_block_size) {
      throw ::dacoexec::exception(::dacoexec::errc::invalid_argument, "DEFLATE block size must be in [1, 65535]");
    }
  }
  auto const status = process({ .input_name_ = input,
    .output_name_ = output,
    .force_ = force,
    .compress_ = compress->parsed(),
    .format_ = format,
    .algorithm_ = algorithm,
    .block_size_ = block_size,
    .level_ = level,
    .output_limit_ = output_limit,
    .table_log_ = table_log });
  if (auto const *error = status.error_if()) {
    auto const code = dacoexec::make_error_code(*error);
    std::cerr << "dacoexec [" << code.category().name() << ':' << code.value() << "]: " << code.message();
    if (error->has_offset_) { std::cerr << " at bit " << error->bit_offset_; }
    std::cerr << '\n';
    return 1;
  }
  return 0;
} catch (dacoexec::exception const &error) {
  std::cerr << "dacoexec [" << error.code().category().name() << ':' << error.code().value() << "]: " << error.what()
            << '\n';
  return 1;
} catch (std::exception const &error) {
  std::cerr << "dacoexec: " << error.what() << '\n';
  return 1;
} catch (...) {
  std::cerr << "dacoexec: Unknown failure\n";
  return 1;
}
