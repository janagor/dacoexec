//! Strict seekable ZIP index and selected-entry reader. Only done certifies plaintext.
#ifndef DACOEXEC_ZIP_DECODER_HPP
#define DACOEXEC_ZIP_DECODER_HPP
#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <dacoexec/archive.hpp>// IWYU pragma: export
#include <dacoexec/decoder.hpp>
#include <dacoexec/deflate/decoder.hpp>
#include <dacoexec/detail/support/crc32.hpp>
#include <dacoexec/detail/zip/index.hpp>// IWYU pragma: export
#include <limits>
#include <span>

namespace dacoexec::detail::zip {
class entry_reader
{
  enum class phase : std::uint8_t { boundary, local, fields, descriptor, fetch, payload };
  phase phase_ = phase::local;
  codec::session state_{};
  dacoexec::deflate::decoder inflater_;
  std::array<std::byte, sentinel16> name_{};
  // Reuse directory storage as the local record and compressed-data page
  // after resolving the nearest higher local offset.
  directory neighbours_;
  std::uint64_t boundary_{};
  std::array<std::byte, local_size> header_{};
  support::range_request read_{};
  dacoexec::zip::entry entry_{};
  std::uint64_t metadata_limit_{};
  std::uint64_t plain_{};
  std::uint64_t packed_{};
  std::uint64_t base_{};
  std::uint64_t end_{};
  std::size_t used_{};
  std::uint32_t crc_{};
  bool wide_{};

  using outcome = codec::step_result;

  static auto more() noexcept -> outcome { return outcome::success(step_status::yielded); }

  [[nodiscard]] auto invalid(field what) const noexcept -> outcome
  { return outcome::fail(at_byte(errc::invalid_archive, what, read_.offset_)); }

  auto locate(archive::range_source auto &source) noexcept -> outcome
  {
    auto const next = neighbours_.step(source, 1);
    if (auto const *error = next.error_if()) { return outcome::fail(*error); }
    if (*next.value_if() == index_status::entry) {
      auto const offset = neighbours_.current().local_offset_;
      if (offset > entry_.local_offset_) { boundary_ = std::min(boundary_, offset); }
    } else if (*next.value_if() == index_status::done) {
      if (!contains_range(boundary_, entry_.local_offset_, local_size)) { return invalid(field::payload_size); }
      phase_ = phase::local;
    }
    return more();
  }

  auto local() noexcept -> outcome
  {
    if (u32(header_, 0) != local_signature) { return invalid(field::signature); }
    if (u16(header_, local_at::flags) != entry_.flags_
        || u16(header_, local_at::method) != static_cast<std::uint16_t>(entry_.method_)) {
      return invalid(field::method);
    }
    auto const length = static_cast<std::size_t>(u16(header_, local_at::name)) + u16(header_, local_at::extra);
    if (u16(header_, local_at::name) != entry_.info_.name_.size()) { return invalid(field::name); }
    if (local_size + length > metadata_limit_) { return outcome::fail({ errc::capacity_exceeded, field::extra }); }
    auto const offset = entry_.local_offset_ + local_size;
    if (!contains_range(boundary_, offset, length)) { return invalid(field::extra); }
    base_ = offset + length;
    if (!contains_range(boundary_, base_, packed_)) { return invalid(field::payload_size); }
    end_ = base_ + packed_;
    read_ = { .offset_ = offset, .size_ = length };
    phase_ = phase::fields;
    return more();
  }

  auto fetch() noexcept -> outcome
  {
    auto const taken = state_.progress_.input_bytes_;
    auto const left = packed_ - taken;
    used_ = 0;
    read_ = { .offset_ = base_ + taken,
      .size_ = static_cast<std::size_t>(std::min<std::uint64_t>(left, codec::step_slice)) };
    phase_ = phase::fetch;
    return more();
  }

  auto fields() noexcept -> outcome
  {
    auto const name = entry_.info_.name_;
    if (!std::ranges::equal(name, bytes(neighbours_.data_).first(name.size()))) { return invalid(field::name); }
    sizes record{ .plain_ = u32(header_, local_at::plain), .packed_ = u32(header_, local_at::packed) };
    wide_ = entry_.wide_sizes_ || record.wide();
    if (!record.expand(bytes(neighbours_.data_).subspan(name.size(), u16(header_, local_at::extra)))) {
      return invalid(field::extra);
    }
    auto const descriptor = (entry_.flags_ & descriptor_flag) != 0;
    auto const matches = [descriptor](std::uint64_t actual, std::uint64_t expected) -> bool {
      return actual == expected || (descriptor && actual == 0);
    };
    if (!matches(u32(header_, local_at::crc), entry_.crc_) || !matches(record.plain_, plain_)
        || !matches(record.packed_, packed_)) {
      return outcome::fail(at_byte(errc::invalid_archive, field::payload_size, entry_.local_offset_ + local_at::crc));
    }
    if (!descriptor) { return fetch(); }
    phase_ = phase::descriptor;
    read_ = { .offset_ = end_,
      .size_ = (wide_ ? wide_descriptor_bytes : descriptor_bytes) - sizeof(descriptor_signature) };
    return more();
  }

  auto descriptor() noexcept -> outcome
  {
    auto const signed_size = wide_ ? wide_descriptor_bytes : descriptor_bytes;
    auto const signed_record = read_.size_ == signed_size;
    auto const record = bytes(neighbours_.data_).subspan(signed_record ? 4U : 0U);
    auto const packed = wide_ ? u64(record, 4) : u32(record, 4);
    auto const plain = wide_ ? u64(record, 12) : u32(record, 8);
    if (u32(record, 0) == entry_.crc_ && packed == packed_ && plain == plain_) {
      end_ += read_.size_;
      return fetch();
    }
    // A real CRC can equal the optional signature. Try unsigned first and
    // request the four extra bytes only if that interpretation failed.
    if (!signed_record && u32(record, 0) == descriptor_signature) {
      read_.size_ = signed_size;
      return more();
    }
    return invalid(field::checksum);
  }

  auto verify() noexcept -> outcome
  {
    auto &progress = state_.progress_;
    if (progress.input_bytes_ != packed_ || progress.delivered_bytes_ != plain_) {
      return outcome::fail(at_byte(errc::invalid_archive, field::plain_size, base_ + progress.input_bytes_));
    }
    if (crc_ != entry_.crc_) {
      return outcome::fail(at_byte(errc::checksum_mismatch, field::checksum, base_ + progress.input_bytes_));
    }
    progress.verified_bytes_ = progress.delivered_bytes_;
    progress.members_ = 1;
    return outcome::success(step_status::done);
  }

  auto inflate(bytes input, bool final, std::span<std::byte> &output) noexcept -> outcome
  {
    // One unit of parent work delegates at most one unit to the child.
    // Charge its partial progress on every return, including errors.
    auto const status = inflater_.step(input, final, output, 1);
    auto const child = inflater_.progress();
    used_ += child.consumed_;
    auto &progress = state_.progress_;
    progress.consumed_ += child.consumed_;
    progress.written_ += child.written_;
    progress.input_bytes_ = child.input_bytes_;
    progress.bit_offset_ = child.bit_offset_;
    progress.decoded_bytes_ = child.decoded_bytes_;
    progress.delivered_bytes_ = child.delivered_bytes_;
    progress.blocks_ = child.blocks_;
    crc_ = support::extend_crc32(crc_, output.first(child.written_));
    output = output.subspan(child.written_);
    if (auto const *error = status.error_if()) {
      auto translated = *error;
      // The policy was checked at reset. Over-expansion now means the
      // DEFLATE payload disagrees with the directory's plaintext size.
      if (translated.code_ == errc::output_limit_exceeded) {
        translated.code_ = errc::invalid_archive;
        translated.field_ = field::plain_size;
      }
      if (translated.has_offset_) {
        if (base_ > (std::numeric_limits<std::uint64_t>::max() - translated.bit_offset_) / support::bits_per_byte) {
          translated.has_offset_ = false;
          translated.bit_offset_ = 0;
        } else {
          translated.bit_offset_ += base_ * support::bits_per_byte;
        }
      }
      return outcome::fail(translated);
    }
    if (*status.value_if() == step_status::done) { return verify(); }
    if (*status.value_if() == step_status::need_input) { return fetch(); }
    return status;
  }

  auto payload(std::span<std::byte> &output) noexcept -> outcome
  {
    auto const input = bytes(neighbours_.data_).first(read_.size_).subspan(used_);
    auto const final = read_.offset_ + read_.size_ == base_ + packed_;
    if (entry_.method_ == dacoexec::zip::method::deflate) { return inflate(input, final, output); }
    auto const count = std::min(input.size(), output.size());
    auto &progress = state_.progress_;
    auto const moved = codec::advance_bytes_as_bits(progress.bit_offset_, count);
    if (auto const *error = moved.error_if()) { return outcome::fail(*error); }
    std::ranges::copy(input.first(count), output.begin());
    crc_ = support::extend_crc32(crc_, input.first(count));
    output = output.subspan(count);
    used_ += count;
    progress.input_bytes_ += count;
    progress.consumed_ += count;
    progress.written_ += count;
    progress.delivered_bytes_ += count;
    progress.decoded_bytes_ += count;
    if (count < input.size()) { return outcome::success(step_status::need_output); }
    return final ? verify() : fetch();
  }

  auto advance(archive::range_source auto &source, std::span<std::byte> &output) noexcept -> outcome
  {
    if (phase_ == phase::boundary) { return locate(source); }
    if (phase_ == phase::payload) { return payload(output); }
    if (phase_ == phase::descriptor && !contains_range(boundary_, read_.offset_, read_.size_)) {
      return invalid(field::payload_size);
    }
    auto storage = phase_ == phase::local ? std::span<std::byte>(header_) : std::span<std::byte>(neighbours_.data_);
    auto const status = read_.advance(source, boundary_, storage);
    if (auto const *error = status.error_if()) { return outcome::fail(*error); }
    if (!*status.value_if()) { return more(); }
    switch (phase_) {
    case phase::local:
      return local();
    case phase::fields:
      return fields();
    case phase::descriptor:
      return descriptor();
    case phase::fetch:
      phase_ = phase::payload;
      return more();
    default:
      return outcome::fail({ errc::invalid_state, field::session });
    }
  }

public:
  auto reset(dacoexec::zip::entry const &item, dacoexec::zip::limits const &policy = {}) noexcept -> result<void>
  {
    state_ = {};
    entry_ = {};
    auto const &info = item.info_;
    if (!info.size_ || !info.compressed_size_ || info.name_.empty() || info.name_.size() > name_.size()
        || item.directory_end_ < item.directory_offset_
        || !contains_range(item.archive_size_, item.directory_end_, end_size) || info.index_ >= item.member_count_
        || !contains_range(item.directory_offset_, item.local_offset_, local_size)
        || (item.method_ == dacoexec::zip::method::store && info.size_ != info.compressed_size_)) {
      return result<void>::fail({ errc::invalid_argument, field::session });
    }
    if (!supported(item.method_, item.flags_)) {
      return result<void>::fail({ errc::unsupported_coder, field::method });
    }
    if (item.archive_size_ > policy.max_input_bytes_) {
      return result<void>::fail({ errc::input_limit_exceeded, field::input });
    }
    if (*info.size_ > policy.max_output_bytes_) {
      return result<void>::fail({ errc::output_limit_exceeded, field::output });
    }
    entry_ = item;
    plain_ = *info.size_;
    packed_ = *info.compressed_size_;
    if (info.name_.data() != name_.data()) { std::ranges::copy(info.name_, name_.begin()); }
    entry_.info_.name_ = bytes(name_).first(info.name_.size());
    metadata_limit_ = policy.max_metadata_bytes_;
    auto const reopened = neighbours_.reopen(item, policy);
    if (auto const *error = reopened.error_if()) { return result<void>::fail(*error); }
    boundary_ = item.directory_offset_;
    phase_ = phase::boundary;
    read_ = { .offset_ = item.local_offset_, .size_ = local_size };
    base_ = end_ = 0;
    crc_ = 0;
    state_.reset();
    state_.progress_.reserved_bytes_ = *info.size_;
    return inflater_.reset({ *info.size_ });
  }

  auto step(archive::range_source auto &source, std::span<std::byte> output, work_quota work) noexcept -> outcome
  {
    auto const begin = state_.begin(0, false, work);
    if (auto const *error = begin.error_if()) { return outcome::fail(*error); }
    while (work-- != 0) {
      auto const status = advance(source, output);
      if (!status.has_value() || *status.value_if() != step_status::yielded) { return state_.finish(status); }
    }
    return more();
  }

  auto cancel() noexcept -> outcome { return state_.cancel(); }

  // Snapshot remains valid across the next step.
  // cppcheck-suppress returnByReference
  [[nodiscard]] auto progress() const noexcept -> decode_progress { return state_.progress_; }

  [[nodiscard]] auto metadata() const noexcept -> archive::entry
  {
    auto info = entry_.info_;
    info.verified_ = state_.progress_.complete_;
    return info;
  }

  [[nodiscard]] auto end_offset() const noexcept -> std::uint64_t { return end_; }
};
}// namespace dacoexec::detail::zip

namespace dacoexec::zip {
inline constexpr unsigned decoder_revision = 1;
using decoder = detail::zip::entry_reader;
}// namespace dacoexec::zip
#endif
