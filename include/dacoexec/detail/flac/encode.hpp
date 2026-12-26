//! Native FLAC frame encoding with constant, verbatim and fixed subframes.
#ifndef DACOEXEC_DETAIL_FLAC_ENCODE_HPP
#define DACOEXEC_DETAIL_FLAC_ENCODE_HPP
#include <dacoexec/detail/flac/wire.hpp>
#include <dacoexec/detail/integer_coding/write.hpp>
#include <dacoexec/detail/integer_coding/zigzag.hpp>
#include <dacoexec/detail/support/flac_crc.hpp>
#include <vector>

namespace dacoexec::detail::flac {
using buffer = std::vector<std::byte>;
using channel_data = std::span<std::int64_t const>;

// NOLINTBEGIN(cppcoreguidelines-avoid-magic-numbers,readability-magic-numbers) RFC 9639 frame and subframe packing.
inline void append(buffer &output, bytes data) { std::ranges::copy(data, std::back_inserter(output)); }

// NOLINTNEXTLINE(bugprone-easily-swappable-parameters) Frame number, sample count, channel count.
inline void start_frame(buffer &output, std::uint64_t number, unsigned count, unsigned channels)
{
  output.clear();
  // Fixed block numbering, explicit 16-bit block size, inherit rate and depth.
  output.push_back(std::byte{ 0xff });
  output.push_back(std::byte{ 0xf8 });
  output.push_back(std::byte{ 0x70 });
  output.push_back(static_cast<std::byte>((channels - 1) << 4U));
  auto const size = number_size(number);
  if (size == 1) {
    output.push_back(static_cast<std::byte>(number));
  } else {
    auto const prefix = 0xffU << (8 - size);
    auto tail = 6 * (size - 1);
    output.push_back(static_cast<std::byte>(prefix | (number >> tail)));
    while (tail != 0) {
      tail -= 6;
      output.push_back(static_cast<std::byte>(128U | ((number >> tail) & 63U)));
    }
  }
  append(output, support::write_be(static_cast<std::uint16_t>(count - 1)));
  output.push_back(static_cast<std::byte>(support::extend_flac_crc8(0, output)));
}

struct prediction
{
  unsigned order_{};
  unsigned parameter_{};
  bool verbatim_ = true;
};

inline auto residual(channel_data values, unsigned index, unsigned order) noexcept -> std::int64_t
{
  auto value = values.subspan(index).front();
  for (unsigned i = 0; i < order; ++i) { value -= fixed.at(order).at(i) * values.subspan(index - 1 - i).front(); }
  return value;
}

// Estimate k from the mean folded residual, then compare the actual
// number of bits for each predictor against verbatim. Exclude INT32_MIN.
inline auto select(channel_data values, unsigned width) noexcept -> prediction
{
  prediction choice;
  auto cost = std::uint64_t{ width } * values.size();
  constexpr std::int64_t maximum = std::numeric_limits<std::int32_t>::max();
  for (unsigned order = 0; order < fixed.size() && order < values.size(); ++order) {
    std::uint64_t sum{};
    unsigned index = order;
    for (; index < values.size(); ++index) {
      auto const error = residual(values, index, order);
      if (error > maximum || error < -maximum) { break; }
      sum += integer_coding::zigzag_encode(error);
    }
    if (index != values.size()) { continue; }
    auto const mean = sum / (values.size() - order);
    auto const parameter = std::min(14U, static_cast<unsigned>(std::bit_width(mean >> 1U)));
    // Method 0, one partition, four-bit parameter.
    std::uint64_t size = (order * width) + 10;
    for (index = order; index < values.size() && size < cost; ++index) {
      auto const folded = integer_coding::zigzag_encode(residual(values, index, order));
      size += *integer_coding::checked::rice_bit_length(folded, parameter).value_if();
    }
    if (size < cost) {
      choice = { .order_ = order, .parameter_ = parameter, .verbatim_ = false };
      cost = size;
    }
  }
  return choice;
}

inline void write_channel(auto &writer, channel_data values, unsigned width)
{
  // Unbounded back inserter, widths never exceed 64 bits.
  auto const put = [&](std::uint64_t bits, unsigned size) -> void {
    static_cast<void>(bit::write_low(writer, bits, size));
  };
  if (std::ranges::all_of(values, [first = values.front()](auto sample) -> bool { return sample == first; })) {
    put(0, octet);
    put(static_cast<std::uint64_t>(values.front()), width);
    return;
  }
  auto const choice = select(values, width);
  auto const order = choice.order_;
  put(choice.verbatim_ ? 2 : (8 + order) << 1U, octet);
  for (auto sample : values.first(choice.verbatim_ ? values.size() : order)) {
    put(static_cast<std::uint64_t>(sample), width);
  }
  if (choice.verbatim_) { return; }
  auto const shift = choice.parameter_;
  put(shift, 10);
  for (unsigned index = order; index < values.size(); ++index) {
    auto const folded = integer_coding::zigzag_encode(residual(values, index, order));
    // FLAC unary uses zero runs, the opposite polarity from write_rice.
    auto zeros = static_cast<unsigned>(folded >> shift);
    while (zeros >= 64) {
      put(0, 64);
      zeros -= 64;
    }
    put(1, zeros + 1);
    put(folded, shift);
  }
}

struct frame_writer
{
  buffer output_;
  std::vector<std::int64_t> channel_;

  auto encode(bytes part, pcm::layout format, pcm::geometry geometry, std::uint64_t number) -> status
  {
    auto const count = static_cast<unsigned>(part.size() / geometry.frame_bytes_);
    channel_.resize(count);
    start_frame(output_, number, count, format.channels_);
    bit::output bits(std::back_inserter(output_));
    for (unsigned ch = 0; ch < format.channels_; ++ch) {
      auto offset = ch * geometry.sample_bytes_;
      for (auto &sample : channel_) {
        sample = unpack(part.subspan(offset, geometry.sample_bytes_));
        if (!fits(sample, format.bits_per_sample_)) { return status::fail({ errc::invalid_argument, field::integer }); }
        offset += geometry.frame_bytes_;
      }
      write_channel(bits, channel_, format.bits_per_sample_);
    }
    static_cast<void>(bits.finish());
    append(output_, support::write_be(support::extend_flac_crc16(0, output_)));
    return status::success();
  }
};

// NOLINTEND(cppcoreguidelines-avoid-magic-numbers,readability-magic-numbers)
}// namespace dacoexec::detail::flac
#endif
