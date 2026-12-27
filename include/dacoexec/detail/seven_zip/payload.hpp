//! Validate one packed folder, replaying every substream but emitting only the chosen file.
#ifndef DACOEXEC_DETAIL_SEVEN_ZIP_PAYLOAD_HPP
#define DACOEXEC_DETAIL_SEVEN_ZIP_PAYLOAD_HPP
#include <dacoexec/detail/seven_zip/wire.hpp>
#include <dacoexec/lzma/decoder.hpp>
#include <dacoexec/lzma2/decoder.hpp>

namespace dacoexec::detail::seven_zip {
// NOLINTBEGIN(cppcoreguidelines-avoid-magic-numbers,readability-magic-numbers) 7z wire values.
constexpr auto workspace(std::uint32_t dictionary) noexcept -> std::size_t
{
  if (dictionary < lzma::minimum_dictionary) { return 0; }
  return dacoexec::lzma2::decoder::workspace_size({ .dictionary_size_ = dictionary });
}

constexpr auto more() noexcept -> outcome { return outcome::success(step_status::yielded); }

class payload
{
  enum class stage : std::uint8_t { fetch, decode, split, drain };
  stage next_ = stage::fetch;
  folder info_{};
  std::array<part, entry_capacity> parts_{};
  std::uint64_t extent_{};
  unsigned selected_{};
  unsigned index_{};
  std::uint64_t file_bytes_{};
  std::uint64_t replayed_{};
  std::uint32_t packed_crc_{};
  std::uint32_t plain_crc_{};
  std::uint32_t file_crc_{};
  bool last_{};
  std::array<std::byte, codec::step_slice> input_{};
  std::array<std::byte, codec::step_slice + xz::word> output_{};
  support::range_request read_{};
  std::size_t used_{};
  std::size_t offset_{};
  std::size_t pending_{};
  std::size_t residual_{};
  std::size_t sent_{};
  xz::pipeline pipeline_{};
  dacoexec::lzma::decoder first_;
  dacoexec::lzma2::decoder second_;

  auto request(std::uint64_t consumed) noexcept -> outcome
  {
    read_ = { .offset_ = info_.offset_ + consumed,
      .size_ = static_cast<std::size_t>(std::min<std::uint64_t>(info_.packed_ - consumed, input_.size())) };
    used_ = 0;
    next_ = stage::fetch;
    return more();
  }

  auto fetch(archive::range_source auto &source) noexcept -> outcome
  {
    auto const ready = read_.advance(source, extent_, input_);
    if (auto const *bad = ready.error_if()) { return outcome::fail(*bad); }
    if (*ready.value_if()) { next_ = stage::decode; }
    return more();
  }

  auto decompress(bytes input, bool final, storage output, decode_progress &counts) noexcept -> outcome
  {
    switch (info_.method_) {
    case method::lzma: {
      auto const step = first_.step(input, final, output, 1);
      counts = first_.progress();
      return step;
    }
    case method::lzma2: {
      auto const step = second_.step(input, final, output, 1);
      counts = second_.progress();
      return step;
    }
    case method::copy:
      std::ranges::copy(input, output.begin());
      counts.consumed_ = counts.written_ = input.size();
      return outcome::success(final ? step_status::done : step_status::need_input);
    }
    return outcome::fail({ errc::unsupported_coder, field::method });
  }

  auto decode(decode_progress &progress) noexcept -> outcome
  {
    auto const input = bytes(input_).first(read_.size_).subspan(used_);
    auto const final = input.size() == info_.packed_ - progress.input_bytes_;
    auto const block = storage(output_);
    auto const output = block.subspan(residual_, codec::step_slice);
    decode_progress counts{};
    auto const result = decompress(input, final, output, counts);
    auto const consumed = counts.consumed_;
    packed_crc_ = support::extend_crc32(packed_crc_, input.first(consumed));
    used_ += consumed;
    progress.input_bytes_ += consumed;
    progress.consumed_ += consumed;
    auto const moved = codec::advance_bytes_as_bits(progress.bit_offset_, consumed);
    if (auto const *bad = moved.error_if()) { return outcome::fail(*bad); }
    if (auto const *bad = result.error_if()) {
      auto error = *bad;
      if (error.has_offset_) {
        if (info_.offset_ > (maximum - error.bit_offset_) / 8) { return outcome::fail({ error.code_, error.field_ }); }
        error.bit_offset_ += info_.offset_ * 8;
      }
      return outcome::fail(error);
    }
    last_ = *result.value_if() == step_status::done;
    if (last_ && progress.input_bytes_ != info_.packed_) {
      return outcome::fail({ errc::invalid_payload, field::payload_size });
    }
    if (!last_ && counts.written_ == 0) {
      if (*result.value_if() == step_status::need_input) { return request(progress.input_bytes_); }
      return more();
    }
    pipeline_.delta(output.first(counts.written_), true);
    auto const available = residual_ + counts.written_;
    residual_ = last_ || info_.filters_.branch_ == xz::bcj::none ? 0 : available % xz::word;
    pending_ = available - residual_;
    offset_ = 0;
    auto const plain = block.first(pending_);
    pipeline_.branch(plain, true);
    plain_crc_ = support::extend_crc32(plain_crc_, plain);
    next_ = stage::split;
    return more();
  }

  [[nodiscard]] auto finish(decode_progress &progress) const noexcept -> outcome
  {
    if (replayed_ != info_.plain_ || index_ != info_.count_) {
      return outcome::fail({ errc::invalid_payload, field::plain_size });
    }
    if ((info_.packed_crc_ && *info_.packed_crc_ != packed_crc_)
        || (info_.plain_crc_ && *info_.plain_crc_ != plain_crc_)) {
      return outcome::fail({ errc::checksum_mismatch, field::checksum });
    }
    if (info_.plain_crc_ || parts_.at(selected_).crc_) { progress.verified_bytes_ = progress.decoded_bytes_; }
    progress.blocks_ = 1;
    return outcome::success(step_status::done);
  }

  auto split(decode_progress &progress) noexcept -> outcome
  {
    if (index_ < info_.count_ && file_bytes_ == parts_.at(index_).size_) {
      auto const expected = parts_.at(index_).crc_;
      if (expected && *expected != file_crc_) { return outcome::fail({ errc::checksum_mismatch, field::checksum }); }
      ++index_;
      file_bytes_ = 0;
      file_crc_ = 0;
      return more();
    }
    if (offset_ == pending_) {
      if (last_) { return finish(progress); }
      auto const tail = bytes(output_).subspan(pending_, residual_);
      if (pending_ != 0) { std::ranges::copy(tail, output_.begin()); }
      next_ = stage::decode;
      return more();
    }
    if (index_ == info_.count_) { return outcome::fail({ errc::invalid_payload, field::plain_size }); }
    auto const left = parts_.at(index_).size_ - file_bytes_;
    auto const count = static_cast<std::size_t>(std::min<std::uint64_t>(pending_ - offset_, left));
    file_crc_ = support::extend_crc32(file_crc_, bytes(output_).subspan(offset_, count));
    if (index_ == selected_) {
      progress.decoded_bytes_ += count;
      sent_ = offset_;
      next_ = stage::drain;
    }
    file_bytes_ += count;
    replayed_ += count;
    offset_ += count;
    return more();
  }

  auto drain(codec::step_io &pages) noexcept -> outcome
  {
    if (pages.output_.empty()) { return outcome::success(step_status::need_output); }
    auto const moved = pages.drain(bytes(output_).subspan(sent_, offset_ - sent_));
    if (auto const *bad = moved.error_if()) { return outcome::fail(*bad); }
    sent_ += *moved.value_if();
    if (sent_ == offset_) { next_ = stage::split; }
    return more();
  }

public:
  auto start(std::uint64_t extent,
    folder const &info,
    std::span<part const> parts,
    unsigned selected,
    storage memory) noexcept -> status
  {
    info_ = info;
    extent_ = extent;
    std::ranges::copy(parts, parts_.begin());
    selected_ = selected;
    index_ = 0;
    file_bytes_ = replayed_ = 0;
    file_crc_ = plain_crc_ = packed_crc_ = 0;
    residual_ = 0;
    last_ = false;
    pipeline_ = { .chain_ = info.filters_ };
    static_cast<void>(request(0));
    if (info.method_ == method::lzma) {
      return first_.reset({ .max_output_bytes_ = info.plain_,
                            .max_input_bytes_ = info.packed_,
                            .max_dictionary_bytes_ = info.dictionary(),
                            .raw_ = dacoexec::lzma::raw_stream{ .properties_ = info.props_, .size_ = info.plain_ } },
        memory);
    }
    if (info.method_ == method::lzma2) {
      return second_.reset(
        { .max_output_bytes_ = info.plain_, .max_input_bytes_ = info.packed_, .dictionary_size_ = info.dictionary() },
        memory);
    }
    return status::success();
  }

  [[nodiscard]] auto replayed() const noexcept -> std::uint64_t { return replayed_; }

  auto advance(archive::range_source auto &source, codec::step_io &pages) noexcept -> outcome
  {
    switch (next_) {
    case stage::fetch:
      return fetch(source);
    case stage::decode:
      return decode(pages.state_.progress_);
    case stage::split:
      return split(pages.state_.progress_);
    case stage::drain:
      return drain(pages);
    }
    return outcome::fail({ errc::invalid_state, field::session });
  }
};

// NOLINTEND(cppcoreguidelines-avoid-magic-numbers,readability-magic-numbers)
}// namespace dacoexec::detail::seven_zip
#endif
