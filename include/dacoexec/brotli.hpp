//! RFC 7932 single-stream encoder.
#ifndef DACOEXEC_BROTLI_HPP
#define DACOEXEC_BROTLI_HPP
#include <dacoexec/brotli_decoder.hpp>// IWYU pragma: export
#include <dacoexec/detail/brotli/encode.hpp>
#include <dacoexec/detail/codec/encode_io.hpp>

namespace dacoexec::brotli {
inline constexpr unsigned default_window = 22;

struct encode_options
{
  std::size_t block_size_ = detail::brotli::page_size;
  std::uint64_t max_input_bytes_ = std::numeric_limits<std::uint64_t>::max();
  std::uint64_t max_output_bytes_ = std::numeric_limits<std::uint64_t>::max();
  unsigned window_bits_ = default_window;
  bool compressed_ = true;
};
}// namespace dacoexec::brotli

namespace dacoexec::detail::brotli {
using dacoexec::brotli::encode_options;

struct buffer
{
  std::vector<std::byte> data_;

  auto write(bytes part) -> status
  {
    data_.insert(data_.end(), part.begin(), part.end());
    return status::success();
  }
};

template<class Output> class writer
{
  Output output_;
  encode_options options_;
  buffer staging_;
  deflate::bit_writer<buffer> bits_{ staging_ };

  auto send() -> status
  {
    auto const written = output_.write(staging_.data_);
    staging_.data_.clear();
    return written;
  }

public:
  writer(Output output, encode_options options) : output_(output), options_(options) {}

  writer(writer const &) = delete;
  auto operator=(writer const &) -> writer & = delete;
  writer(writer &&) = delete;
  auto operator=(writer &&) -> writer & = delete;
  ~writer() = default;

  auto start() -> status
  {
    auto const exponent = options_.window_bits_;
    constexpr unsigned long_code = 7;
    constexpr unsigned short_code = 4;
    if (exponent == short_width) { return bits_.write(0, 1); }
    if (exponent == short_width + 1) { return bits_.write(1, long_code); }
    if (exponent > short_width) { return bits_.write(((exponent - short_width - 1) << 1U) | 1U, short_code); }
    return bits_.write(((exponent - octet) << short_code) | 1U, long_code);
  }

  auto write(bytes part, bool /* final */) -> status
  {
    if (part.empty()) { return status::success(); }
    auto written = bits_.write(0, 3);
    if (written.has_value()) { written = bits_.write(static_cast<unsigned>(part.size() - 1), short_width); }
    if (written.has_value() && options_.compressed_) {
      auto const sequence = parse(part, window(options_.window_bits_));
      deflate::bit_count cost{};
      auto const counted = compressed_writer{ cost }.write(part, sequence);
      if (!counted.has_value()) { return counted; }
      if (cost.bits_ < part.size() * octet) {
        written = bits_.write(0, 1);
        if (written.has_value()) { written = compressed_writer{ bits_ }.write(part, sequence); }
        return written.has_value() ? send() : written;
      }
    }
    if (written.has_value()) { written = bits_.write(1, 1); }
    if (written.has_value()) { written = bits_.align(); }
    if (written.has_value()) { written = bits_.write_aligned(part); }
    return written.has_value() ? send() : written;
  }

  auto finish(encode_statistics &stats) -> status
  {
    auto written = bits_.write(3, 2);
    if (written.has_value()) { written = bits_.align(); }
    if (written.has_value()) { written = send(); }
    if (written.has_value()) {
      stats.frames_ = 1;
      if (stats.input_bytes_ != 0) { ++stats.blocks_; }
    }
    return written;
  }
};
}// namespace dacoexec::detail::brotli

namespace dacoexec::brotli {
template<encode_source Source, encode_sink Sink>
// NOLINTNEXTLINE(cppcoreguidelines-missing-std-forward) Borrow callbacks as lvalues.
[[nodiscard]] auto encode(Source &&source, Sink &&sink, encode_options options = {}, std::stop_token const &stop = {})
  -> result<encode_statistics>
{
  if (options.window_bits_ < detail::brotli::min_window || options.window_bits_ > detail::brotli::max_window) {
    return result<encode_statistics>::fail({ errc::invalid_argument, field::window });
  }
  return detail::codec::encode_stream(source,
    sink,
    options,
    std::stop_token{ stop },
    { .maximum_ = detail::brotli::page_size, .last_block_ = true },
    [options](auto output) -> auto { return detail::brotli::writer{ output, options }; });
}
}// namespace dacoexec::brotli
#endif
