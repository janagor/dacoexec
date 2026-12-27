//! Native XZ encoding with an explicit block and index budget.
#ifndef DACOEXEC_XZ_ENCODER_HPP
#define DACOEXEC_XZ_ENCODER_HPP
#include <dacoexec/detail/xz/wire.hpp>
#include <dacoexec/lzma2/encoder.hpp>

namespace dacoexec::xz {
struct encode_options
{
  static constexpr std::size_t maximum_block = 1U << 20U;
  std::size_t block_size_ = maximum_block;
  std::size_t chunk_size_ = detail::lzma::search_window;
  std::uint64_t max_input_bytes_ = detail::lzma::unknown;
  std::uint64_t max_output_bytes_ = detail::lzma::unknown;
  std::size_t max_records_ = limits{}.max_records_;
  lzma::properties properties_{};
  lzma2::reset_policy reset_ = lzma2::reset_policy::solid;
  check check_ = check::crc64;
  filters filters_{};
};
}// namespace dacoexec::xz

namespace dacoexec::detail::xz {
using dacoexec::xz::encode_options;
using buffer = std::vector<std::byte>;

inline void put(buffer &output, bytes data) { output.insert(output.end(), data.begin(), data.end()); }

inline void vli(buffer &output, std::uint64_t number)
{
  while (number >= integer::continuation) {
    output.push_back(static_cast<std::byte>((number & integer::mask) | integer::continuation));
    number >>= integer::bits;
  }
  output.push_back(static_cast<std::byte>(number));
}

inline void flags(buffer &output, check identifier)
{
  output.push_back(std::byte{});
  output.push_back(static_cast<std::byte>(identifier));
}

inline void align(buffer &output) { output.insert(output.end(), padding(output.size()), std::byte{}); }

inline auto block_header(encode_options options, std::size_t packed, std::size_t plain) -> buffer
{
  buffer header;
  auto const chain = options.filters_;
  auto const branches = chain.branch_ != bcj::none;
  auto const delta = chain.delta_distance_ != 0;
  auto const extra = static_cast<unsigned>(branches) + static_cast<unsigned>(delta);
  header.push_back(std::byte{});
  header.push_back(static_cast<std::byte>(packed_flag | plain_flag | extra));
  vli(header, packed);
  vli(header, plain);
  if (branches) {
    header.push_back(static_cast<std::byte>(chain.branch_));
    if (chain.start_offset_ == 0) {
      header.push_back(std::byte{});
    } else {
      header.push_back(static_cast<std::byte>(word));
      put(header, support::write_u32_le(chain.start_offset_));
    }
  }
  if (delta) {
    header.push_back(static_cast<std::byte>(delta_id));
    header.push_back(std::byte{ 1 });
    header.push_back(static_cast<std::byte>(chain.delta_distance_ - 1));
  }
  header.push_back(static_cast<std::byte>(lzma2_id));
  header.push_back(std::byte{ 1 });
  header.push_back(lzma2::dictionary_property(options.properties_.dictionary_size_));
  align(header);
  header.front() = static_cast<std::byte>(header.size() / word);
  put(header, support::write_u32_le(support::crc32(header)));
  return header;
}

template<class Output> struct writer
{
  Output output_;
  encode_options options_;
  buffer records_;
  std::size_t count_{};
  std::uint64_t plain_{};

  auto start() -> status
  {
    buffer header;
    put(header, magic);
    flags(header, options_.check_);
    put(header, support::write_u32_le(support::crc32(bytes(header).last(2))));
    return output_.write(header);
  }

  auto write(bytes input, bool /* final */) -> status
  {
    if (input.empty()) { return status::success(); }
    if (count_ == options_.max_records_) { return status::fail({ errc::capacity_exceeded, field::block_count }); }
    if (input.size() > max_vli - plain_) { return status::fail({ errc::numeric_overflow, field::plain_size }); }
    plain_ += input.size();
    buffer filtered(input.begin(), input.end());
    pipeline transform{ .chain_ = options_.filters_ };
    transform.branch(filtered, false);
    transform.delta(filtered, false);
    buffer packed;
    lzma2::chunks chunks;
    auto remaining = bytes(filtered);
    while (!remaining.empty()) {
      auto const part = remaining.first(std::min(options_.chunk_size_, remaining.size()));
      auto const added = chunks.append(packed, part, options_.properties_, options_.reset_);
      if (!added.has_value()) { return added; }
      remaining = remaining.subspan(part.size());
    }
    put(packed, lzma2::end);
    auto output = block_header(options_, packed.size(), input.size());
    put(output, packed);
    auto const length = check_size(options_.check_);
    auto const unpadded = output.size() + length;
    align(output);
    auto const digest = support::write_le(extend(options_.check_, 0, input));
    put(output, bytes(digest).first(length));

    // Reserve room for two nine-byte integers, count, alignment and footer.
    constexpr std::size_t allowance = 64;
    if (records_.size() > std::min<std::uint64_t>(records_.max_size(), max_index) - allowance) {
      return status::fail({ errc::numeric_overflow, field::block_count });
    }
    vli(records_, unpadded);
    vli(records_, input.size());
    ++count_;
    if (output.size() > max_vli - output_.written_.get()) {
      return status::fail({ errc::numeric_overflow, field::output });
    }
    return output_.write(output);
  }

  auto finish(encode_statistics &stats) -> status
  {
    buffer index{ std::byte{} };
    vli(index, count_);
    put(index, records_);
    align(index);
    auto const backward = static_cast<std::uint32_t>(index.size() / word);
    put(index, support::write_u32_le(support::crc32(index)));
    buffer footer;
    put(footer, support::write_u32_le(backward));
    flags(footer, options_.check_);
    put(index, support::write_u32_le(support::crc32(footer)));
    put(index, footer);
    put(index, tail);
    if (index.size() > max_vli - stats.output_bytes_) {
      return status::fail({ errc::numeric_overflow, field::output });
    }
    auto const written = output_.write(index);
    if (written.has_value()) {
      stats.frames_ = 1;
      stats.blocks_ = count_;
    }
    return written;
  }
};
}// namespace dacoexec::detail::xz

namespace dacoexec::xz {
template<encode_source Source, encode_sink Sink>
// NOLINTNEXTLINE(cppcoreguidelines-missing-std-forward) Borrow callbacks as lvalues.
[[nodiscard]] auto encode(Source &&source, Sink &&sink, encode_options options = {}, std::stop_token const &stop = {})
  -> result<encode_statistics>
{
  if (!detail::lzma2::supported(options.properties_) || options.reset_ > lzma2::reset_policy::independent
      || !detail::xz::valid(options.check_) || !detail::xz::valid(options.filters_)) {
    return result<encode_statistics>::fail({ errc::invalid_argument, field::flags });
  }
  if (options.chunk_size_ == 0 || options.chunk_size_ > detail::lzma::search_window) {
    return result<encode_statistics>::fail({ errc::invalid_argument, field::limits });
  }

  return detail::codec::encode_stream(source,
    sink,
    options,
    std::stop_token{ stop },
    { .maximum_ = encode_options::maximum_block, .last_block_ = true },
    [options](
      auto output) -> auto { return detail::xz::writer{ .output_ = output, .options_ = options, .records_ = {} }; });
}
}// namespace dacoexec::xz
#endif
