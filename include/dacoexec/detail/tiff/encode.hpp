//! Independent TIFF compression for each padded, predicted strip or tile.
#ifndef DACOEXEC_DETAIL_TIFF_ENCODE_HPP
#define DACOEXEC_DETAIL_TIFF_ENCODE_HPP
#include <dacoexec/detail/bit/output.hpp>
#include <dacoexec/detail/lzw/dictionary.hpp>
#include <dacoexec/detail/tiff/transform.hpp>
#include <dacoexec/zlib/encoder.hpp>
#include <vector>

namespace dacoexec::detail::tiff {
using buffer = std::vector<std::byte>;

inline void pack_row(bytes row, buffer &out)
{
  while (!row.empty()) {
    auto const limit = std::min<std::size_t>(pack_limit, row.size());
    std::size_t repeat = 1;
    while (repeat < limit && row.subspan(repeat).front() == row.front()) { ++repeat; }
    if (repeat >= 3) {
      out.push_back(static_cast<std::byte>((2 * pack_limit) + 1 - repeat));
      out.push_back(row.front());
      row = row.subspan(repeat);
      continue;
    }
    std::size_t length = 1;
    while (length < limit) {
      auto const rest = row.subspan(length);
      if (rest.size() >= 3 && rest.front() == rest.subspan(1).front() && rest.front() == rest.subspan(2).front()) {
        break;
      }
      ++length;
    }
    out.push_back(static_cast<std::byte>(length - 1));
    std::ranges::copy(row.first(length), std::back_inserter(out));
    row = row.subspan(length);
  }
}

inline void encode_codes(bytes input, buffer &out)
{
  bit::output bits(std::back_inserter(out));
  unsigned width = initial_width;
  constexpr unsigned first = end_code + 1;
  unsigned next = first;
  bool prior = false;
  lzw::encoder_dictionary dictionary(first);
  auto const emit = [&](unsigned code) -> void { static_cast<void>(bit::write_low(bits, code, width)); };
  auto const phrase = [&](unsigned code) -> void {
    emit(code);
    if (prior) { grow(width, ++next); }
    prior = true;
  };
  emit(clear_code);
  for (auto byte : input) {
    if (auto code = dictionary.push(byte)) {
      phrase(*code);
      // TIFF clears a full dictionary. The unmatched suffix is the first
      // literal of the next phrase, so push it into the new dictionary.
      if (next == lzw::code_count - 2) {
        emit(clear_code);
        dictionary = lzw::encoder_dictionary(first);
        static_cast<void>(dictionary.push(byte));
        next = first;
        prior = false;
        width = initial_width;
      }
    }
  }
  if (auto code = dictionary.pending()) { phrase(*code); }
  emit(end_code);
  static_cast<void>(bits.finish());
}

struct encoder
{
  buffer raw_;
  buffer encoded_;

  auto encode(record const &data, block const &current, bytes raster, std::stop_token const &stop) -> status
  {
    raw_.resize(current.size_);
    transform copy;
    while (!copy.advance<true>(data, current, raster, raw_)) {
      if (stop.stop_requested()) { return status::success(); }
    }
    auto const method = data.spec_.compression_;
    encoded_.clear();
    if (method == compression::raw) {
      raw_.swap(encoded_);
    } else if (method == compression::packbits) {
      auto rest = bytes(raw_);
      while (!rest.empty() && !stop.stop_requested()) {
        pack_row(rest.first(data.shape_.block_stride_), encoded_);
        rest = rest.subspan(data.shape_.block_stride_);
      }
    } else if (method == compression::lzw) {
      encode_codes(raw_, encoded_);
    } else {
      auto rest = bytes(raw_);
      auto const read = [&](storage page) -> read_result {
        auto const part = rest.first(std::min(page.size(), rest.size()));
        std::ranges::copy(part, page.begin());
        rest = rest.subspan(part.size());
        return { .count_ = part.size(), .final_ = rest.empty() };
      };
      auto const write = [&](bytes part) -> write_result {
        encoded_.insert(encoded_.end(), part.begin(), part.end());
        return { .accepted_ = part.size() };
      };
      auto const encoded = dacoexec::zlib::encode(read, write, {}, stop);
      if (auto const *bad = encoded.error_if()) { return status::fail(*bad); }
    }
    return status::success();
  }
};
}// namespace dacoexec::detail::tiff
#endif
