#include "../src/decoder_driver.hpp"
#include "../src/decoder_storage.hpp"
#include "cmake/strict/brotli_cases.hpp"
#include "cmake/strict/bzip2_cases.hpp"
#include "cmake/strict/flac_cases.hpp"
#include "cmake/strict/gif_cases.hpp"
#include "cmake/strict/huffman_cases.hpp"
#include "cmake/strict/lz_cases.hpp"
#include "cmake/strict/lzma2_cases.hpp"
#include "cmake/strict/lzma_cases.hpp"
#include "cmake/strict/native_probes.hpp"
#include "cmake/strict/png_cases.hpp"
#include "cmake/strict/qoi_cases.hpp"
#include "cmake/strict/rle_cases.hpp"
#include "cmake/strict/seven_zip_cases.hpp"
#include "cmake/strict/stream_cases.hpp"
#include "cmake/strict/tar_cases.hpp"
#include "cmake/strict/tiff_cases.hpp"
#include "cmake/strict/trace_cases.hpp"
#include "cmake/strict/utility_cases.hpp"
#include "cmake/strict/xz_cases.hpp"
#include "cmake/strict/zip_cases.hpp"
#include "cmake/strict/zstd_cases.hpp"
#include "support/archive_cases.hpp"
#include "support/codec_cases.hpp"
#include "support/encode_cases.hpp"
#include "support/peak_allocations.hpp"
#include <dacoexec/ans.hpp>
#include <dacoexec/arithmetic.hpp>
#include <dacoexec/bit.hpp>
#include <dacoexec/brotli.hpp>
#include <dacoexec/bzip2.hpp>
#include <dacoexec/context_range.hpp>
#include <dacoexec/decoder.hpp>
#include <dacoexec/deflate_decoder.hpp>
#include <dacoexec/detail/ans/payload.hpp>
#include <dacoexec/detail/arithmetic/payload.hpp>
#include <dacoexec/detail/byte_block.hpp>
#include <dacoexec/detail/codec/checked_encode_source.hpp>
#include <dacoexec/detail/codec/checked_parallel.hpp>
#include <dacoexec/detail/codec/frame_header.hpp>
#include <dacoexec/detail/codec/native_fields.hpp>
#include <dacoexec/detail/codec/output_frame.hpp>
#include <dacoexec/detail/codec/step.hpp>
#include <dacoexec/detail/huffman/parallel_decoder.hpp>
#include <dacoexec/detail/model/alphabet.hpp>
#include <dacoexec/detail/support/byte.hpp>
#include <dacoexec/detail/support/crc32.hpp>
#include <dacoexec/errc.hpp>
#include <dacoexec/flac.hpp>
#include <dacoexec/gzip.hpp>
#include <dacoexec/huffman.hpp>
#include <dacoexec/huffman_decoder.hpp>
#include <dacoexec/image.hpp>
#include <dacoexec/integer.hpp>
#include <dacoexec/lz4.hpp>
#include <dacoexec/lzf.hpp>
#include <dacoexec/lzma.hpp>
#include <dacoexec/lzma2.hpp>
#include <dacoexec/numeric.hpp>
#include <dacoexec/packing.hpp>
#include <dacoexec/ppm.hpp>
#include <dacoexec/ppm3.hpp>
#include <dacoexec/result.hpp>
#include <dacoexec/rle.hpp>
#include <dacoexec/rle_decoder.hpp>
#include <dacoexec/seven_zip.hpp>
#include <dacoexec/snappy.hpp>
#include <dacoexec/tiff.hpp>
#include <dacoexec/timeseries.hpp>
#include <dacoexec/trace.hpp>
#include <dacoexec/views.hpp>
#include <dacoexec/xz.hpp>
#include <dacoexec/zlib.hpp>

#include <algorithm>
#include <array>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <exception>
#include <initializer_list>
#include <iostream>
#include <iterator>
#include <limits>
#include <memory>
#include <new>
#include <optional>
#include <ranges>
#include <span>
#include <stdexcept>
#include <string_view>
#include <type_traits>
#include <utility>
#include <vector>

namespace {
using dacoexec::test::allocation_statistics;
using dacoexec::test::peak_allocations;
namespace huffman = dacoexec::huffman;
constexpr auto memory_block_size = huffman::encode_options{}.block_size_;
constexpr std::size_t view_memory_block_size = std::size_t{ 64 } * 1024;

// SplitMix64 gives reproducible, near-uniform bytes without retaining PRNG state.
[[nodiscard]] auto source_byte(std::uint64_t offset, bool high_entropy) -> std::byte
{
  if (!high_entropy) { return std::byte{ 0 }; }
  constexpr std::uint64_t increment = 0x9e3779b97f4a7c15ULL;
  constexpr std::uint64_t first_multiplier = 0xbf58476d1ce4e5b9ULL;
  constexpr std::uint64_t second_multiplier = 0x94d049bb133111ebULL;
  constexpr unsigned first_shift = 30;
  constexpr unsigned second_shift = 27;
  constexpr unsigned final_shift = 31;
  // Repeat one pseudorandom frame so both stream lengths exercise identical
  // frame costs. Different random frames can cross a vector growth boundary
  // during trial encoding, independently of total stream length.
  auto value = (offset % memory_block_size) + increment;
  value = (value ^ (value >> first_shift)) * first_multiplier;
  value = (value ^ (value >> second_shift)) * second_multiplier;
  value ^= value >> final_shift;
  return static_cast<std::byte>(static_cast<std::uint8_t>(value));
}

template<class Generator> struct checking_sink
{
  std::remove_cv_t<Generator> expected_;
  std::uint64_t count_ = 0;

  auto write(std::span<std::byte const> bytes) -> void
  {
    std::uint64_t position = count_;
    for (auto byte : bytes) {
      if (byte != expected_(position++)) { throw std::logic_error("Decoded content mismatch"); }
    }
    if (bytes.size() > std::numeric_limits<std::uint64_t>::max() - count_) {
      throw std::overflow_error("Sink count overflow");
    }
    count_ += bytes.size();
  }
};

// This source has a shared cursor and a void postfix increment: it is genuinely
// single-pass and never owns the complete input or archive.
template<class Generator> class generated_bytes : public std::ranges::view_interface<generated_bytes<Generator>>
{
  std::uint64_t size_;
  std::uint64_t position_ = 0;
  Generator generator_;
  std::optional<std::byte> current_;

public:
  generated_bytes(std::uint64_t size, Generator generator) : size_(size), generator_(std::move(generator)) {}

  class iterator
  {
    generated_bytes *source_;

  public:
    using iterator_concept = std::input_iterator_tag;
    using iterator_category = std::input_iterator_tag;
    using value_type = std::byte;
    using difference_type = std::ptrdiff_t;

    explicit iterator(generated_bytes *source) : source_(source) {}

    auto operator*() const -> std::byte
    {
      if (!source_->current_) { source_->current_.emplace(source_->generator_(source_->position_)); }
      return source_->current_.value();
    }

    auto operator++() -> iterator &
    {
      ++source_->position_;
      source_->current_.reset();
      return *this;
    }

    auto operator++(int) -> void { ++*this; }

    auto operator==([[maybe_unused]] std::default_sentinel_t sentinel) const -> bool
    { return source_->position_ == source_->size_; }
  };

  auto begin() -> iterator { return iterator{ this }; }

  [[nodiscard]] auto end() const -> std::default_sentinel_t { return {}; }
};

struct file_sink
{
  std::FILE *file_;
  std::uint64_t count_ = 0;

  auto write(std::span<std::byte const> bytes) -> dacoexec::result<void>
  {
    if (std::fwrite(bytes.data(), 1, bytes.size(), file_) != bytes.size()) {
      return dacoexec::result<void>::fail({ dacoexec::errc::io_error, dacoexec::field::output });
    }
    count_ += bytes.size();
    return dacoexec::result<void>::success();
  }
};

constexpr std::size_t release_block_size = 8192;

struct peaks
{
  std::size_t encoding_;
  std::size_t decoding_;
};

// Regression ceilings for this block size, in KiB. See docs/archive-formats.md.
// NOLINTBEGIN(cppcoreguidelines-avoid-magic-numbers,readability-magic-numbers)
auto ceilings(std::string_view selector) -> peaks
{
  if (selector == "huffman") { return { .encoding_ = 128, .decoding_ = 128 }; }
  if (selector == "rans" || selector == "rans4" || selector == "arithmetic" || selector == "adaptive-range"
      || selector == "binary" || selector == "context-binary") {
    return { .encoding_ = 64, .decoding_ = 64 };
  }
  if (selector == "tans") { return { .encoding_ = 96, .decoding_ = 96 }; }
  if (selector == "rle") { return { .encoding_ = 32, .decoding_ = 32 }; }
  if (selector == "snappy") { return { .encoding_ = 52, .decoding_ = 16 }; }
  if (selector == "bzip2") { return { .encoding_ = 1728, .decoding_ = 656 }; }
  if (selector == "lz4") { return { .encoding_ = 645, .decoding_ = 128 }; }
  if (selector == "lzss") { return { .encoding_ = 448, .decoding_ = 32 }; }
  if (selector == "adaptive-huffman") { return { .encoding_ = 32, .decoding_ = 32 }; }
  if (selector == "lz77") { return { .encoding_ = 896, .decoding_ = 32 }; }
  if (selector == "lz78") { return { .encoding_ = 896, .decoding_ = 320 }; }
  if (selector == "lzw") { return { .encoding_ = 448, .decoding_ = 64 }; }
  if (selector == "bwt-rle") { return { .encoding_ = 160, .decoding_ = 64 }; }
  if (selector == "ppm") { return { .encoding_ = 5376, .decoding_ = 5376 }; }
  if (selector == "range1") { return { .encoding_ = 192, .decoding_ = 192 }; }
  if (selector == "range2") { return { .encoding_ = 5376, .decoding_ = 5376 }; }
  if (selector == "ppm-c" || selector == "ppm-d") { return { .encoding_ = 10240, .decoding_ = 10240 }; }
  if (selector == "fse") { return { .encoding_ = 64, .decoding_ = 96 }; }
  if (selector == "deflate" || selector == "zlib" || selector == "gzip") {
    return { .encoding_ = 4096, .decoding_ = 16 };
  }
  throw std::logic_error("Missing codec memory ceiling");
}

// NOLINTEND(cppcoreguidelines-avoid-magic-numbers,readability-magic-numbers)
auto const close_file = [](std::FILE *value) noexcept -> void {
  // NOLINTNEXTLINE(cppcoreguidelines-owning-memory)
  static_cast<void>(std::fclose(value));
};

// Exactly one full BZh9 block after the first RLE, without materializing
// either the plaintext or the expanded result.
void check_bzip2_memory()
{
  constexpr std::size_t capacity = 900000;
  constexpr std::size_t bytes_per_record = 5;
  constexpr std::size_t originals = 255;
  constexpr auto size = (capacity / bytes_per_record) * originals;
  constexpr std::size_t encode_factor = 17;
  constexpr std::size_t overhead = std::size_t{ 64 } * 1024;
  auto const generate = [](std::uint64_t) -> std::byte { return std::byte{ 'R' }; };
  std::vector<std::byte> wire;
  wire.reserve(overhead);
  peak_allocations const writer;
  auto source = generated_bytes(size, generate);
  auto sink = std::back_inserter(wire);
  auto const encoded = dacoexec::test::encode_checked(source, sink, dacoexec::bzip2::encode_options{});
  auto const encoding = writer.bytes();
  if (!writer.released() || encoding > (capacity * encode_factor) + overhead || encoded.input_bytes_ != size
      || encoded.blocks_ != 1) {
    throw std::logic_error("Invalid bzip2 level 9 encoder workspace or run count");
  }
  checking_sink<decltype(generate)> restored{ .expected_ = generate };
  dacoexec::client::decoder_storage storage;
  dacoexec::bzip2::decoder decoder;
  auto const scratch = storage.acquire(decoder.workspace_size());
  dacoexec::client::range_reader pages(wire);
  peak_allocations const reader;
  auto const reset = decoder.reset({ .max_output_bytes_ = size }, scratch);
  auto const status = dacoexec::client::drive(decoder, pages, restored);
  auto const decoding = reader.bytes();
  auto const decoded = decoder.progress();
  if (!reset.has_value() || !status.has_value() || !decoded.complete_ || reader.attempts() != 0
      || decoded.delivered_bytes_ != size || decoded.verified_bytes_ != size || decoded.blocks_ != 1
      || restored.count_ != size) {
    throw std::logic_error("Invalid bzip2 level 9 decoder workspace or expanded size");
  }
  std::cout << "bzip2 level=9 size=" << size << " encode=" << encoding << " decode=" << decoding << '\n';
}

void check_codec_memory(bool high_entropy)
{
  constexpr std::size_t run_length = 16;
  auto repetition = release_block_size;
  auto generate = [high_entropy, &repetition](std::uint64_t offset) -> std::byte {
    return high_entropy ? source_byte(offset % repetition, true) : static_cast<std::byte>((offset / run_length) % 2);
  };

  std::unique_ptr<std::FILE, decltype(close_file)> file(std::tmpfile(), close_file);
  if (!file) { throw std::runtime_error("Cannot create temporary archive"); }
  auto read = [&file](std::uint64_t) -> std::byte {
    auto const value = std::fgetc(file.get());
    if (value == EOF) { throw std::runtime_error("Short temporary archive"); }
    return static_cast<std::byte>(static_cast<unsigned char>(value));
  };
  using plain = generated_bytes<decltype(generate)>;
  using wire = generated_bytes<decltype(read)>;
  using sink = checking_sink<decltype(generate)>;
  dacoexec::client::decoder_storage storage;
  auto check = [&](std::string_view name, auto, auto encode, auto decode, auto options) -> void {
    if constexpr (std::is_same_v<decltype(options), dacoexec::bzip2::encode_options>) {
      options.level_ = 1;
      // A 16-byte run takes five post-RLE bytes. Each repetition fills one BZh1 block.
      constexpr std::size_t capacity = 100000;
      constexpr std::size_t record = 5;
      repetition = high_entropy ? capacity : (capacity / record) * run_length;
    } else {
      if (name != "lz4") { options.block_size_ = release_block_size; }
      repetition = options.block_size_;
    }
    // The caller supplies its workspace before measuring the decoder.
    std::span<std::byte> scratch;
    if constexpr (requires { typename decltype(decode)::decoder_type; }) {
      using decoder = typename decltype(decode)::decoder_type;
      scratch = storage.acquire(decoder::workspace_size(options.block_size_));
    }
    if constexpr (requires { typename decltype(decode)::stream_type; }) {
      using decoder = typename decltype(decode)::stream_type;
      scratch = storage.acquire(decoder::workspace_size());
    }
    // The function pointer arguments consume mutable single-pass sources and sinks.
    // NOLINTBEGIN(misc-const-correctness)
    auto const run = [&](std::uint64_t blocks) -> peaks {
      auto const size = blocks * repetition;
      if (std::fseek(file.get(), 0, SEEK_SET) != 0) { throw std::runtime_error("Cannot rewind archive"); }
      plain source(size, generate);
      file_sink compressed{ .file_ = file.get() };
      peak_allocations const writer;
      auto const encoded = encode(source, compressed, options);
      if constexpr (std::is_same_v<decltype(options), dacoexec::bzip2::encode_options>) {
        if (encoded.blocks_ != blocks) { throw std::logic_error("Expected a complete BZh1 block per repetition"); }
      }
      auto const encoding = writer.bytes();
      if (!writer.released() || encoded.input_bytes_ != size || encoded.output_bytes_ != compressed.count_) {
        throw std::logic_error("Encoder retained memory or reported incorrect counts");
      }
      if (std::fseek(file.get(), 0, SEEK_SET) != 0) { throw std::runtime_error("Cannot rewind archive"); }
      wire archive(compressed.count_, read);
      checking_sink<decltype(generate)> restored{ .expected_ = generate };
      peak_allocations const reader;
      auto const decoded = [&] {
        if constexpr (requires { typename decltype(decode)::decoder_type; }) {
          using decoder = typename decltype(decode)::decoder_type;
          return dacoexec::test::checked_stats(dacoexec::test::read_archive_with_scratch<decoder>(
            archive, restored, { options.block_size_, size }, scratch));
        } else {
          if constexpr (requires { typename decltype(decode)::stream_type; }) {
            using decoder = typename decltype(decode)::stream_type;
            return dacoexec::test::checked_stats(dacoexec::test::read_archive_with_scratch<decoder>(
              archive, restored, { .max_output_bytes_ = size }, scratch));
          } else {
            return dacoexec::test::checked_stats(decode(archive, restored, {}));
          }
        }
      }();
      auto const decoding = reader.bytes();
      if ((
            requires { typename decltype(decode)::decoder_type; }
            || requires { typename decltype(decode)::stream_type; } || name == "deflate" || name == "gzip"
            || name == "zlib")
          && reader.attempts() != 0) {
        throw std::logic_error("Strict decoder allocated memory");
      }
      if (!reader.released() || decoded.input_bytes_ != compressed.count_ || decoded.output_bytes_ != size
          || restored.count_ != size) {
        throw std::logic_error("Decoder retained memory or reported incorrect counts");
      }
      return { .encoding_ = encoding, .decoding_ = decoding };
    };
    // NOLINTEND(misc-const-correctness)
    constexpr std::size_t kib = 1024;
    auto const short_run = run(8);
    auto const long_run = run(128);
    auto const limit = ceilings(name);
    std::cout << name << " high_entropy=" << high_entropy << " encode=" << short_run.encoding_ << ','
              << long_run.encoding_ << " decode=" << short_run.decoding_ << ',' << long_run.decoding_ << '\n';
    if (long_run.encoding_ > short_run.encoding_ || long_run.decoding_ > short_run.decoding_
        || short_run.encoding_ > limit.encoding_ * kib || short_run.decoding_ > limit.decoding_ * kib) {
      throw std::logic_error("Streaming peak grew or exceeded its workspace ceiling");
    }
  };
  dacoexec::test::for_each_codec<plain, file_sink, wire, sink>(check);
}

template<bool use_ans> auto exercise(std::uint64_t size, bool high_entropy = false) -> std::size_t
{
  auto const baseline = allocation_statistics().retained_;
  allocation_statistics().peak_ = baseline;
  auto const generate = [high_entropy](std::uint64_t offset) -> std::byte { return source_byte(offset, high_entropy); };
  generated_bytes source(size, generate);
  static_assert(std::ranges::input_range<decltype(source)>);
  static_assert(!std::ranges::forward_range<decltype(source)>);

  std::unique_ptr<std::FILE, decltype(close_file)> file(std::tmpfile(), close_file);
  if (!file) { throw std::runtime_error("Cannot create temporary archive"); }
  file_sink compressed{ .file_ = file.get() };
  auto const encoded = [&]() -> auto {
    if constexpr (use_ans) {
      return dacoexec::test::encode_checked(
        source, compressed, dacoexec::ans::encode_options{ .block_size_ = memory_block_size });
    } else {
      return dacoexec::test::encode_checked(
        source, compressed, huffman::encode_options{ .block_size_ = memory_block_size });
    }
  }();
  auto const expected_frames = (size / memory_block_size) + (size % memory_block_size != 0 ? 1U : 0U);
  if (encoded.input_bytes_ != size || encoded.output_bytes_ != compressed.count_
      || encoded.frames_ != expected_frames) {
    throw std::logic_error("Compression statistics mismatch");
  }
  if (high_entropy) {
    // DHF1/DAN1 RAW frames add only the fixed 13-byte frame header. Verify
    // this workload actually selects RAW for every frame, rather than merely
    // assuming random bytes exercise that path.
    constexpr std::uint64_t frame_header_bytes = 13;
    constexpr std::uint64_t empty_archive_bytes = 21;
    if (encoded.output_bytes_ != size + empty_archive_bytes + (expected_frames * frame_header_bytes)) {
      throw std::logic_error("High-entropy fixture did not select RAW frames");
    }
  }
  if (std::fseek(file.get(), 0, SEEK_SET) != 0) { throw std::runtime_error("Cannot rewind temporary archive"); }
  generated_bytes archive(compressed.count_, [&file](std::uint64_t) -> std::byte {
    auto const value = std::fgetc(file.get());
    if (value == EOF) { throw std::runtime_error("Temporary archive read failed"); }
    return static_cast<std::byte>(static_cast<unsigned char>(value));
  });
  checking_sink<decltype(generate)> decoded{ .expected_ = generate };
  using decoder_type = std::conditional_t<use_ans, dacoexec::ans::decoder, dacoexec::huffman::decoder>;
  auto const statistics = dacoexec::test::checked_stats(
    dacoexec::test::read_archive<decoder_type>(archive, decoded, { memory_block_size, size }));
  if (statistics.input_bytes_ != compressed.count_ || statistics.output_bytes_ != size || decoded.count_ != size
      || statistics.frames_ != expected_frames) {
    throw std::logic_error("Decompression statistics mismatch");
  }
  return allocation_statistics().peak_ - baseline;
}

// Measure both archive production alone and an encode/decode pipeline, without
// storing the input, archive, or restored output.
auto check_block_lifetime() -> void
{
  auto source =
    generated_bytes(2 * view_memory_block_size, []([[maybe_unused]] std::uint64_t offset) -> std::byte { return {}; });
  auto const adaptor = dacoexec::views::blocks(view_memory_block_size);
  if (!adaptor.has_value()) { throw std::logic_error("Invalid block size"); }
  auto blocks = source | *adaptor.value_if();
  auto cursor = blocks.begin();
  peak_allocations const storage;
  if (cursor == blocks.end()) { throw std::logic_error("Missing first block"); }
  auto const first_peak = storage.bytes();
  ++cursor;
  if (cursor == blocks.end() || storage.bytes() > first_peak) {
    throw std::logic_error("Two block buffers were staged together");
  }
  ++cursor;
  if (cursor != blocks.end() || !storage.released()) {
    throw std::logic_error("Block buffer retained after exhaustion");
  }
}

auto check_integer_memory() -> void
{
  namespace codes = dacoexec::integer;
  constexpr std::size_t capacity = 72;
  constexpr std::size_t byte_bits = 8;
  std::array<std::byte, capacity> buffer{};
  peak_allocations const storage;
  dacoexec::bit_writer writer{ std::span(buffer) };
  if (!codes::write_varint(writer, UINT64_MAX).has_value()) { throw std::logic_error("Invalid integer output"); }
  if (!codes::write_sleb128(writer, INT64_MIN).has_value()) { throw std::logic_error("Invalid integer output"); }
  if (!codes::write_zigzag_uleb128(writer, INT64_MIN).has_value()) { throw std::logic_error("Invalid integer output"); }
  if (!codes::write_fibonacci(writer, UINT64_MAX).has_value()) { throw std::logic_error("Invalid integer output"); }
  if (!codes::write_omega(writer, UINT64_MAX).has_value()) { throw std::logic_error("Invalid integer output"); }
  if (!codes::write_exp_golomb(writer, UINT64_MAX, 0).has_value()) { throw std::logic_error("Invalid integer output"); }
  if (!writer.finish().has_value()) { throw std::logic_error("Integer padding failed"); }
  auto const matches = [](auto status, auto expected) -> bool {
    return status.has_value() && *status.value_if() == expected;
  };
  dacoexec::bit_reader reader;
  if (!reader.reset(buffer, capacity * byte_bits).has_value() || !matches(codes::read_varint(reader), UINT64_MAX)
      || !matches(codes::read_sleb128(reader), INT64_MIN) || !matches(codes::read_zigzag_uleb128(reader), INT64_MIN)
      || !matches(codes::read_fibonacci(reader), UINT64_MAX) || !matches(codes::read_omega(reader), UINT64_MAX)
      || !matches(codes::read_exp_golomb(reader, 0), UINT64_MAX)) {
    throw std::logic_error("Integer memory check round trip failed");
  }
  std::atomic_signal_fence(std::memory_order_seq_cst);
  if (storage.bytes() != 0 || !storage.released()) { throw std::logic_error("Integer code allocated storage"); }
}

auto check_lzf_memory() -> void
{
  constexpr std::size_t count = 8192;
  constexpr std::size_t limit = std::size_t{ 896 } * 1024;
  std::array<std::byte, count> input{};
  for (std::size_t i = 0; i < count; ++i) { input.at(i) = source_byte(i, true); }
  peak_allocations const writer;
  auto const encoded = dacoexec::test::encode_bytes<dacoexec::lzf::encode_options>(input);
  std::atomic_signal_fence(std::memory_order_seq_cst);
  auto const encoding = writer.bytes();
  peak_allocations const reader;
  {
    dacoexec::lzf::decoder decoder;
    std::array<std::byte, count> scratch{}, decoded{};
    if (!decoder.reset({ .expected_size_ = count }, scratch).has_value()
        || !decoder.step(encoded, true, decoded, 4 * count).has_value() || !decoder.progress().complete_
        || decoded != input || !decoder.reset({ .expected_size_ = count }, scratch).has_value()
        || decoder.step({}, true, decoded, 1).has_value() || reader.attempts() != 0 || encoding > limit) {
      throw std::logic_error("LZF block memory check failed");
    }
  }
  std::atomic_signal_fence(std::memory_order_seq_cst);
  if (!reader.released()) { throw std::logic_error("LZF decoder retained storage"); }
  std::cout << "lzf encode=" << encoding << " decode=" << reader.bytes() << '\n';
}

template<class Encoder, class Decoder>
auto check_block_memory(std::string_view name, Encoder encode, Decoder decode, std::size_t limit) -> void
{
  constexpr std::size_t count = 8192;
  constexpr std::size_t overhead = 256;
  std::array<std::byte, count> input{};
  for (std::size_t i = 0; i < count; ++i) { input.at(i) = source_byte(i, true); }
  peak_allocations const writer;
  auto const encoded = encode(input);
  std::atomic_signal_fence(std::memory_order_seq_cst);
  auto const encoding = writer.bytes();
  peak_allocations const reader;
  {
    auto const decoded = decode(encoded);
    std::atomic_signal_fence(std::memory_order_seq_cst);
    if (!std::ranges::equal(decoded, input) || reader.bytes() > count + overhead || encoding > limit) {
      throw std::logic_error("Raw block memory check failed");
    }
  }
  std::atomic_signal_fence(std::memory_order_seq_cst);
  if (!reader.released()) { throw std::logic_error("Raw block decoder retained storage"); }
  std::cout << name << " encode=" << encoding << " decode=" << reader.bytes() << '\n';
}

template<class Decoder> auto check_raw_decoder(auto const &encoded) -> std::array<std::byte, 8192>
{
  std::array<std::byte, 8192> output{}, scratch{};
  peak_allocations const reader;
  Decoder decoder;
  if (!decoder.reset({ .max_output_bytes_ = output.size() }, scratch).has_value()
      || !decoder.step(encoded, true, output, 4 * output.size()).has_value() || !decoder.progress().complete_
      || !decoder.reset({ .max_output_bytes_ = 0 }, {}).has_value() || decoder.step({}, true, {}, 1).has_value()
      || reader.attempts() != 0) {
    throw std::logic_error("Strict raw decoder failed");
  }
  return output;
}

auto check_raw_memory() -> void
{
  constexpr std::size_t count = 8192;
  constexpr std::size_t overhead = 256;
  constexpr std::size_t divisor = 6;
  check_block_memory(
    "lz4",
    [](auto const &data) -> auto { return dacoexec::test::encode_bytes<dacoexec::lz4::block_encode_options>(data); },
    [](auto const &data) -> auto { return check_raw_decoder<dacoexec::lz4::block_decoder>(data); },
    (count * (2 + sizeof(std::size_t))) + overhead);
  check_block_memory(
    "snappy-raw",
    [](auto const &data) -> auto { return dacoexec::test::encode_bytes<dacoexec::snappy::block_encode_options>(data); },
    [](auto const &data) -> auto { return check_raw_decoder<dacoexec::snappy::block_decoder>(data); },
    (count * (2 + sizeof(std::uint32_t))) + (count / divisor) + overhead);
}

auto check_timeseries_memory() -> void
{
  namespace ts = dacoexec::timeseries;
  constexpr std::size_t count = 8192;
  constexpr std::size_t bytes_per_sample = 19;
  std::array<ts::sample, count> input{};
  for (std::size_t i = 0; i < count; ++i) {
    input.at(i) = { .timestamp_ = i, .value_bits_ = std::to_integer<unsigned>(source_byte(i, true)) };
  }
  std::array<std::byte, count * bytes_per_sample> wire{};
  std::array<ts::sample, count> decoded{};
  peak_allocations const counter;
  auto const written = ts::encode(input, wire);
  if (!written.has_value() || !ts::decode(std::span(wire).first(*written.value_if()), count, decoded).has_value()
      || decoded != input || counter.attempts() != 0) {
    throw std::logic_error("Time series memory check failed");
  }
}

auto check_packing_memory() -> void
{
  namespace packing = dacoexec::packing;
  constexpr std::size_t count = 8192;
  constexpr std::size_t width = 8;
  constexpr std::size_t headers = (count / 128) * 9;
  std::array<std::uint64_t, count> input{};
  for (std::size_t i = 0; i < count; ++i) { input.at(i) = std::to_integer<unsigned>(source_byte(i, true)); }
  auto const check = [&input](auto encode, auto decode, std::size_t limit) -> void {
    std::array<std::byte, sizeof(input) + headers> buffer{};
    std::array<std::uint64_t, count> decoded{};
    peak_allocations const counter;
    auto const written = encode(input, std::span(buffer).first(limit));
    if (!written.has_value() || *written.value_if() > limit
        || !decode(std::span(buffer).first(*written.value_if()), decoded).has_value() || decoded != input
        || counter.attempts() != 0) {
      throw std::logic_error("Packing memory check failed");
    }
  };
  check([](auto const &data, auto out) -> auto { return packing::pack(data, width, out); },
    [](auto const &data, auto &out) -> auto { return packing::unpack(data, width, count, out); },
    count);
  check(
    packing::encode_for,
    [](auto const &data, auto &out) -> auto { return packing::decode_for(data, count, out); },
    sizeof(input) + headers);
  check(
    packing::encode_simple8b,
    [](auto const &data, auto &out) -> auto { return packing::decode_simple8b(data, count, out); },
    sizeof(input));
}

auto check_numeric_memory() -> void
{
  namespace numeric = dacoexec::numeric;
  constexpr std::size_t count = 8192;
  std::array<std::uint64_t, count> const input{};
  auto const words = std::span(input);
  auto const bytes = std::as_bytes(words);
  std::array<std::uint64_t, count> output{};
  auto buffer = std::as_writable_bytes(std::span(output));
  {
    peak_allocations const reader;
    if (!numeric::differences(words, output).has_value() || !numeric::second_differences(words, output).has_value()
        || !numeric::xor_previous(words, output).has_value()
        || !numeric::byte_shuffle(bytes, sizeof(std::uint64_t), buffer).has_value()
        || !numeric::bit_shuffle(bytes, sizeof(std::uint64_t), buffer).has_value()
        || !numeric::inverse_differences(words, output).has_value()
        || !numeric::inverse_second_differences(words, output).has_value()
        || !numeric::inverse_xor_previous(words, output).has_value()
        || !numeric::byte_unshuffle(bytes, sizeof(std::uint64_t), buffer).has_value()
        || !numeric::bit_unshuffle(bytes, sizeof(std::uint64_t), buffer).has_value() || output != input
        || reader.attempts() != 0) {
      throw std::logic_error("Numeric transform allocated or failed");
    }
  }
}

void check_range_memory(auto options)
{
  constexpr std::size_t minimum_payload = 6;
  constexpr std::size_t overhead = 256;
  constexpr std::size_t many = 128;
  auto const run = [&](std::size_t frames) -> std::size_t {
    auto remaining = frames;
    auto read = [&](std::span<std::byte> page) -> dacoexec::read_result {
      std::ranges::fill(page, std::byte{ 'A' });
      return { .count_ = page.size(), .final_ = --remaining == 0 };
    };
    auto write = [](std::span<std::byte const> bytes) -> dacoexec::write_result {
      return { .accepted_ = bytes.size() };
    };
    peak_allocations const counter;
    auto const result = encode(read, write, options);
    std::atomic_signal_fence(std::memory_order_seq_cst);
    if (!result.has_value() || result.value_if()->frames_ != frames || !counter.released()) {
      throw std::logic_error("Tiny range encoder failed or retained storage");
    }
    if (options.block_size_ <= minimum_payload && counter.bytes() > overhead) {
      throw std::logic_error("Forced RAW frame allocated range model storage");
    }
    return counter.attempts();
  };
  // Check forced RAW, the flush tie, the first possible win and a compressed run.
  for (auto block : { 1U, 6U, 7U, 32U }) {
    options.block_size_ = block;
    auto const single = run(1);
    if (run(many) > single) { throw std::logic_error("Range encoder allocated again for later frames"); }
  }
}

template<class Decoder, class Options> void check_stream_pages(typename Decoder::limits_type limits, Options options)
{
  constexpr std::size_t dictionary = 4096;
  std::vector<std::byte> scratch(Decoder::workspace_size(limits));
  std::array<std::byte, 97> page{};
  Decoder decoder;
  for (auto size : { dictionary, 32 * dictionary }) {
    auto remaining = size;
    auto read = [&](std::span<std::byte> input) -> dacoexec::read_result {
      auto const count = std::min(input.size(), remaining);
      std::ranges::fill(input.first(count), std::byte{ 'A' });
      remaining -= count;
      return { .count_ = count, .final_ = remaining == 0 };
    };
    std::vector<std::byte> file;
    auto write = [&](std::span<std::byte const> bytes) -> dacoexec::write_result {
      file.insert(file.end(), bytes.begin(), bytes.end());
      return { .accepted_ = bytes.size() };
    };
    auto const encoded = encode(read, write, options);
    if (!encoded.has_value()) { throw std::logic_error("Stream fixture encoding failed"); }
    auto input = std::span<std::byte const>(file);
    std::ranges::fill(scratch, std::byte{ 0xcd });
    peak_allocations const counter;
    if (!decoder.reset(limits, scratch).has_value()) { throw std::logic_error("Stream reset failed"); }
    while (!decoder.progress().complete_) {
      auto const step = decoder.step(input, true, page, 64);
      if (!step.has_value()) { throw std::logic_error("Stream memory probe decode failed"); }
      input = input.subspan(decoder.progress().consumed_);
    }
    if (counter.attempts() != 0 || !input.empty() || decoder.progress().delivered_bytes_ != size) {
      throw std::logic_error("Stream allocation or history wrap failure");
    }
  }
}

void check_seven_zip_memory()
{
  namespace archive = dacoexec::seven_zip;
  constexpr std::size_t dictionary = 4096;
  constexpr unsigned quota = 64;
  constexpr std::byte sample{ 0x73 };
  constexpr std::byte dirty{ 0xcd };
  constexpr archive::limits limits{
    .max_header_bytes_ = dictionary, .max_expanded_header_bytes_ = 0, .max_dictionary_bytes_ = dictionary
  };
  archive::index index;
  archive::decoder stream;
  std::array<std::byte, archive::index::workspace_size(limits)> directory{};
  std::array<std::byte, archive::decoder::workspace_size(limits)> scratch{};
  std::array<std::byte, dictionary> page{};
  for (auto size : { dictionary, dictionary * 32 }) {
    std::vector<std::byte> input(size, sample);
    std::vector<std::byte> file;
    auto write = [&](std::span<std::byte const> bytes) -> dacoexec::write_result {
      file.insert(file.end(), bytes.begin(), bytes.end());
      return { .accepted_ = bytes.size() };
    };
    std::array const entries{ archive::file{ .name_ = "entry", .data_ = input, .method_ = archive::method::lzma2 } };
    if (!archive::encode(entries, write, { .limits_ = limits, .properties_ = { .dictionary_size_ = dictionary } })
          .has_value()) {
      throw std::logic_error("7z memory fixture encoding failed");
    }
    directory.fill(dirty);
    scratch.fill(dirty);
    peak_allocations const counter;
    dacoexec::archive::memory_source const source{ file };
    if (!index.reset(file.size(), limits, directory).has_value()) { throw std::logic_error("7z index reset failed"); }
    auto const next = index.step(source, quota);
    if (!next.has_value() || *next.value_if() != archive::index_status::entry
        || index.current().workspace_size() != scratch.size()
        || !stream.reset(index.current(), limits, scratch).has_value()) {
      throw std::logic_error("7z fixed dictionary workspace failed");
    }
    while (!stream.progress().complete_) {
      if (!stream.step(source, page, quota).has_value()) { throw std::logic_error("7z memory probe decode failed"); }
    }
    if (counter.attempts() != 0 || stream.progress().verified_bytes_ != size || page.front() != sample) {
      throw std::logic_error("7z unexpected allocation or content mismatch");
    }
  }
}

void check_tiff_memory()
{
  constexpr unsigned width = 16;
  constexpr std::size_t stride = width;
  constexpr std::byte sample{ 0xab };
  constexpr std::byte dirty{ 0xcd };
  constexpr unsigned quota = 64;
  dacoexec::tiff::decoder decoder;
  std::array<std::byte, stride * width * 2> scratch{};
  std::array<std::byte, width> row{};
  for (auto height : { width, width * 64 }) {
    std::vector<std::byte> pixels(stride * height, sample);
    dacoexec::image::view const view{
      .layout_ = { .width_ = width, .height_ = height, .order_ = dacoexec::image::order::gray },
      .pixels_ = pixels,
      .palette_ = {}
    };
    std::vector<std::byte> file;
    auto write = [&](std::span<std::byte const> bytes) -> dacoexec::write_result {
      file.insert(file.end(), bytes.begin(), bytes.end());
      return { .accepted_ = bytes.size() };
    };
    if (!dacoexec::tiff::encode(view, write, { .rows_ = width }).has_value()) {
      throw std::logic_error("TIFF memory probe encode failed");
    }
    scratch.fill(dirty);
    peak_allocations const counter;
    dacoexec::archive::memory_source const source{ file };
    dacoexec::tiff::index index;
    if (!index.reset(file.size()).has_value()) { throw std::logic_error("TIFF index reset failed"); }
    auto const next = index.step(source, 512);
    if (!next.has_value() || *next.value_if() != dacoexec::tiff::index_status::page
        || index.current().workspace_size() != scratch.size()
        || !decoder.reset(index.current(), {}, scratch).has_value()) {
      throw std::logic_error("TIFF workspace grew with strip count");
    }
    while (!decoder.progress().complete_) {
      if (!decoder.step(source, row, quota).has_value()) { throw std::logic_error("TIFF memory probe decode failed"); }
    }
    if (counter.attempts() != 0 || decoder.progress().delivered_bytes_ != pixels.size()
        || row.back() != pixels.back()) {
      throw std::logic_error("TIFF memory probe allocation or output mismatch");
    }
  }
}

void check_stream_memory()
{
  check_seven_zip_memory();
  check_tiff_memory();
  constexpr unsigned size = 4096;
  check_stream_pages<dacoexec::lzma::decoder>({ .max_dictionary_bytes_ = size },
    dacoexec::lzma::encode_options{ .block_size_ = size, .properties_ = { .dictionary_size_ = size } });
  check_stream_pages<dacoexec::flac::decoder>(
    { .max_block_size_ = size, .max_channels_ = 2 }, dacoexec::flac::encode_options{ .block_size_ = size });
  check_stream_pages<dacoexec::brotli::decoder>({ .max_window_bits_ = 10, .max_trees_ = 1 },
    dacoexec::brotli::encode_options{ .block_size_ = size, .window_bits_ = 10 });
  check_stream_pages<dacoexec::lzma2::decoder>({ .dictionary_size_ = size },
    dacoexec::lzma2::encode_options{ .block_size_ = size, .properties_ = { .dictionary_size_ = size } });
  check_stream_pages<dacoexec::xz::decoder>({ .max_records_ = 32, .max_dictionary_bytes_ = size },
    dacoexec::xz::encode_options{ .block_size_ = size,
      .chunk_size_ = 257,
      .properties_ = { .dictionary_size_ = size },
      .filters_ = { .branch_ = dacoexec::xz::bcj::arm, .delta_distance_ = 2 } });
}

void check_trace_memory()
{
  {
    peak_allocations const counter;
    if (dacoexec::test::trace_checks() != 0 || counter.attempts() != 0) {
      throw std::logic_error("Observed decoder recovery allocated or failed");
    }
  }
  // Stream empty stored blocks through the same bounded collector.
  namespace tr = dacoexec::trace;
  constexpr std::array block{ std::byte{ 0 }, std::byte{ 0 }, std::byte{ 0 }, std::byte{ 255 }, std::byte{ 255 } };
  for (unsigned const count : { 16U, 160U }) {
    std::vector<std::byte> wire;
    for (unsigned i = 0; i < count; ++i) { wire.insert(wire.end(), block.begin(), block.end()); }
    std::span(wire).last(block.size()).front() = std::byte{ 1 };
    constexpr std::size_t capacity = 8;
    std::array<tr::event, capacity> records{};
    auto pending = std::span(records).subspan(0);
    auto collect = [&](tr::event const &event) noexcept -> tr::control {
      if (pending.empty()) { return tr::control::cancel; }
      pending.front() = event;
      pending = pending.subspan(1);
      return pending.empty() ? tr::control::suppress : tr::control::proceed;
    };
    dacoexec::deflate::decoder decoder;
    peak_allocations const counter;
    constexpr dacoexec::work_quota work = 4096;
    if (!decoder.reset().has_value() || !decoder.step(wire, true, {}, work, collect).has_value()
        || !decoder.progress().complete_ || decoder.progress().blocks_ != count || !pending.empty()
        || decoder.observation().omitted_ + records.size() != decoder.observation().records_
        || counter.attempts() != 0) {
      throw std::logic_error("Observed DEFLATE allocation or event count mismatch");
    }
  }
}

template<class Payload> void check_raw_worker(auto options)
{
  namespace codec = dacoexec::detail::codec;
  // A uniform byte histogram forces a real candidate to reach the RAW cost.
  constexpr std::size_t count = 8192;
  dacoexec::detail::byte_block block{ 0, std::vector<std::byte>(count) };
  for (std::size_t i = 0; i < count; ++i) {
    block.bytes_.at(i) = static_cast<std::byte>(i % dacoexec::detail::model::alphabet_size);
  }
  auto const *original = block.bytes_.data();
  peak_allocations const worker;
  auto const staged = codec::prepare_frame<Payload, decltype(options)>{ options }(std::move(block));
  if (staged.diagnostic_ || staged.frame_.header_.kind_ != codec::native_kind::raw || staged.raw_.size() != count
      || staged.raw_.data() != original || worker.attempts() == 0 || !worker.released()
      || staged.frame_.candidate_.payload_.capacity() != 0) {
    throw std::logic_error("Ordered RAW result retained a candidate or lost its input block");
  }

  codec::output_frame<Payload> sequential;
  sequential.candidate_.configure(options);
  if (!sequential.prepare(staged.raw_).has_value() || sequential.header_.kind_ != codec::native_kind::raw
      || sequential.candidate_.payload_.capacity() == 0) {
    throw std::logic_error("Sequential RAW fallback discarded its reusable buffer");
  }
  peak_allocations const reuse;
  if (!sequential.prepare(staged.raw_).has_value() || reuse.attempts() != 0) {
    throw std::logic_error("Sequential RAW fallback reallocated an identical candidate");
  }
}

void check_huffman_worker_memory()
{
  namespace codec = dacoexec::detail::codec;
  namespace support = dacoexec::detail::support;
  using dacoexec::detail::huffman::batch_worker;
  using dacoexec::errc;
  using dacoexec::failure;
  using dacoexec::field;
  constexpr auto body_start = (codec::native_archive_size + codec::frame_header_size) * support::bits_per_byte;
  constexpr auto size_start = (codec::native_archive_size + codec::size_field_offset) * support::bits_per_byte;
  constexpr auto crc_start = (codec::native_archive_size + codec::crc_field_offset) * support::bits_per_byte;

  for (bool const singleton : { false, true }) {
    // Invalid all-zero table with a feasible size, or a valid singleton
    // table with a one-byte payload claiming the full 16 MiB frame.
    constexpr auto table_size = dacoexec::detail::model::alphabet_size;
    auto const size = singleton ? codec::native_max_frame : support::bits_per_byte;
    codec::owned_body body{ .header_ = { .kind_ = codec::native_kind::compressed,
                              .uncompressed_size_ = static_cast<std::uint32_t>(size),
                              .payload_size_ = 1 },
      .start_ = body_start,
      .bytes_ = std::vector<std::byte>(table_size + 1) };
    if (singleton) { body.bytes_.at('A') = std::byte{ 1 }; }
    auto const expected = singleton ? failure{ errc::invalid_payload, field::plain_size, size_start }
                                    : failure{ errc::invalid_frame, field::literal_tree, body_start };
    peak_allocations const counter;
    auto const result = batch_worker{}(std::move(body));
    if (result.diagnostic_ != expected || !result.bytes_.empty() || counter.attempts() != 0) {
      throw std::logic_error("DHF1 worker allocated before rejecting impossible metadata");
    }
  }

  for (bool const damaged : { false, true }) {
    constexpr std::uint32_t size = codec::step_slice + 1;
    codec::owned_body body{
      .header_ = { .kind_ = codec::native_kind::raw, .uncompressed_size_ = size, .payload_size_ = size },
      .start_ = body_start,
      .bytes_ = std::vector<std::byte>(size, std::byte{ 'A' })
    };
    body.header_.crc32_ = support::crc32(body.bytes_);
    if (damaged) { body.bytes_.back() ^= std::byte{ 1 }; }
    auto const *original = body.bytes_.data();
    peak_allocations const counter;
    auto const result = batch_worker{}(std::move(body));
    if (counter.attempts() != 0) { throw std::logic_error("DHF1 RAW worker allocated another frame"); }
    if (damaged) {
      if (result.diagnostic_ != failure{ errc::checksum_mismatch, field::checksum, crc_start }
          || !result.bytes_.empty()) {
        throw std::logic_error("DHF1 RAW worker failed to reject corruption in the last CRC slice");
      }
    } else if (result.diagnostic_ || result.bytes_.size() != size || result.bytes_.data() != original) {
      throw std::logic_error("DHF1 RAW worker did not reuse the acquired bytes");
    }
  }
}

void check_rle_memory()
{
  {
    peak_allocations const counter;
    if (dacoexec::test::utility_checks() != 0 || dacoexec::test::bzip2_checks() != 0
        || dacoexec::test::native_checks() != 0 || dacoexec::test::huffman_checks() != 0
        || dacoexec::test::lzf_checks() != 0 || dacoexec::test::lz4_checks() != 0
        || dacoexec::test::snappy_checks() != 0 || dacoexec::test::trace_checks() != 0
        || dacoexec::test::deflate_checks() != 0 || dacoexec::test::gzip_checks() != 0
        || dacoexec::test::zlib_checks() != 0 || dacoexec::test::recovery_checks() != 0
        || dacoexec::test::fragmentation_checks() != 0 || counter.attempts() != 0) {
      throw std::logic_error("Strict decoder recovery allocated or failed");
    }
  }
  constexpr std::size_t capacity = 8192;
  for (auto frames : { 2U, 20U }) {
    std::vector<std::byte> const plain(frames * capacity, std::byte{ 0 });
    auto const wire = dacoexec::test::encode_bytes<dacoexec::rle::encode_options>(plain, { .block_size_ = capacity });
    std::array<std::byte, capacity> scratch{};
    std::array<std::byte, 4096> output{};
    peak_allocations const counter;
    dacoexec::rle::decoder decoder;
    if (!decoder.reset({ capacity, plain.size() }, scratch).has_value()) {
      throw std::logic_error("DRL1 reset failed");
    }
    auto input = std::span(wire);
    bool interrupted = false;
    for (;;) {
      auto const step = decoder.step(input, true, output, 1);
      if (!step.has_value()) { throw std::logic_error("DRL1 step failed"); }
      auto const progress = decoder.progress();
      input = input.subspan(progress.consumed_);
      if (*step.value_if() == dacoexec::step_status::done) { break; }
      if (!interrupted && progress.decoded_bytes_ == capacity && progress.consumed_ == 0 && !progress.verified_bytes_) {
        // The first of two CRC slices has completed.
        auto const cancelled = decoder.cancel();
        if (!cancelled.value_if() || *cancelled.value_if() != dacoexec::step_status::cancelled
            || !decoder.reset({ capacity, plain.size() }, scratch).has_value()) {
          throw std::logic_error("DRL1 cancellation failed");
        }
        interrupted = true;
        input = std::span(wire);
      }
    }
    if (!interrupted || decoder.progress().delivered_bytes_ != plain.size() || decoder.progress().frames_ != frames
        || counter.attempts() != 0) {
      throw std::logic_error("Strict DRL1 allocation or count mismatch");
    }
  }
}

}// namespace

auto main(int argc, char **argv) -> int
{
  try {
    constexpr std::size_t probe_alignment = 64;
    constexpr std::size_t probe_size = 257;
    auto const baseline = allocation_statistics().retained_;
    auto *probe = ::operator new(probe_size, std::align_val_t{ probe_alignment });
    auto const tracked = allocation_statistics().retained_ == baseline + probe_size;
    auto *aligned_probe = probe;
    auto probe_space = probe_size;
    auto const aligned = std::align(probe_alignment, probe_size, aligned_probe, probe_space) == probe;
    ::operator delete(probe, std::align_val_t{ probe_alignment });
    if (!tracked || !aligned || allocation_statistics().retained_ != baseline) {
      throw std::logic_error("Aligned allocation tracking failed");
    }
    auto const arguments = std::span(argv, static_cast<std::size_t>(argc));
    if (arguments.size() > 1 && std::string_view(arguments.subspan(1).front()) == "--large") {
      constexpr auto large_size = (std::uint64_t{ 1 } << 32U) + 4096U;
      static_cast<void>(exercise<false>(large_size));
      static_cast<void>(exercise<true>(large_size));
    } else {
      check_range_memory(dacoexec::context_range::encode_options{});
      check_range_memory(
        dacoexec::context_range::encode_options{ .coder_ = dacoexec::context_range::entropy_coder::range2 });
      check_range_memory(dacoexec::ppm::encode_options{});
      check_range_memory(dacoexec::ppm3::encode_options{});
      check_range_memory(dacoexec::ppm3::encode_options{ .coder_ = dacoexec::ppm3::entropy_coder::ppm_d });
      {
        std::vector<std::byte> scratch(dacoexec::tar::bzip2_decoder::workspace_size());
        peak_allocations const counter;
        if (!dacoexec::test::compressed_tar_checks(scratch) || counter.attempts() != 0) {
          throw std::logic_error("Strict compressed TAR allocation or reuse failure");
        }
      }
      {
        peak_allocations const counter;
        if (dacoexec::test::seven_zip_checks() != 0 || counter.attempts() != 0) {
          throw std::logic_error("Strict 7z allocation or reuse failure");
        }
        if (dacoexec::test::tiff_checks() != 0 || counter.attempts() != 0) {
          throw std::logic_error("Strict TIFF allocation or reuse failure");
        }
        if (dacoexec::test::png_checks() != 0 || counter.attempts() != 0) {
          throw std::logic_error("Strict PNG allocation or reuse failure");
        }
        if (dacoexec::test::tar_checks() != 0 || counter.attempts() != 0) {
          throw std::logic_error("Strict TAR allocation or reuse failure");
        }
        if (dacoexec::test::zstd_checks() != 0 || counter.attempts() != 0) {
          throw std::logic_error("Strict Zstandard allocation or reuse failure");
        }
        if (dacoexec::test::flac_checks() != 0 || counter.attempts() != 0) {
          throw std::logic_error("Strict FLAC allocation or reuse failure");
        }
        if (dacoexec::test::brotli_checks() != 0 || counter.attempts() != 0) {
          throw std::logic_error("Strict Brotli allocation or reuse failure");
        }
        if (dacoexec::test::lzma_checks() != 0 || dacoexec::test::lzma2_checks() != 0
            || dacoexec::test::xz_checks() != 0 || counter.attempts() != 0) {
          throw std::logic_error("Strict LZMA allocation or reuse failure");
        }
        if (dacoexec::test::gif_checks() != 0 || counter.attempts() != 0) {
          throw std::logic_error("Strict GIF allocation or reuse failure");
        }
        if (dacoexec::test::qoi_checks() != 0 || counter.attempts() != 0) {
          throw std::logic_error("Strict QOI allocation or reuse failure");
        }
        if (dacoexec::test::zip_checks() != 0 || counter.attempts() != 0) {
          throw std::logic_error("Strict ZIP allocation or reuse failure");
        }
      }
      check_stream_memory();
      check_trace_memory();
      check_rle_memory();
      check_huffman_worker_memory();
      using ans_coder = dacoexec::ans::entropy_coder;
      for (auto profile : { ans_coder::rans, ans_coder::rans4, ans_coder::tans }) {
        check_raw_worker<dacoexec::detail::ans::packed_candidate>(dacoexec::ans::encode_options{ .coder_ = profile });
      }
      using arithmetic_coder = dacoexec::arithmetic::entropy_coder;
      for (auto profile : { arithmetic_coder::static_range,
             arithmetic_coder::adaptive_range,
             arithmetic_coder::binary,
             arithmetic_coder::context_binary }) {
        check_raw_worker<dacoexec::detail::arithmetic::packed_candidate>(
          dacoexec::arithmetic::encode_options{ .coder_ = profile });
      }
      check_integer_memory();
      check_numeric_memory();
      check_packing_memory();
      check_timeseries_memory();
      check_lzf_memory();
      check_raw_memory();
      check_bzip2_memory();
      check_codec_memory(false);
      check_codec_memory(true);
      check_block_lifetime();
      constexpr auto smaller_size = memory_block_size * 2U;
      constexpr auto larger_size = memory_block_size * 16U;
      for (bool const high_entropy : { false, true }) {
        auto const smaller_huffman_peak = exercise<false>(smaller_size, high_entropy);
        auto const larger_huffman_peak = exercise<false>(larger_size, high_entropy);
        auto const smaller_ans_peak = exercise<true>(smaller_size, high_entropy);
        auto const larger_ans_peak = exercise<true>(larger_size, high_entropy);
        // Permit one extra frame for implementation-dependent capacity differences.
        if (larger_huffman_peak > smaller_huffman_peak + memory_block_size
            || larger_ans_peak > smaller_ans_peak + memory_block_size) {
          std::cerr << "high_entropy=" << high_entropy << " huffman peaks=" << smaller_huffman_peak << ','
                    << larger_huffman_peak << " ans peaks=" << smaller_ans_peak << ',' << larger_ans_peak << '\n';
          throw std::logic_error("Retained allocation grows with stream length");
        }
      }
    }
    return 0;
  } catch (std::exception const &error) {
    std::cerr << error.what() << '\n';
    return 1;
  }
}
