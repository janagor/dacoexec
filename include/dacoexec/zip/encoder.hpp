//! Single-pass ZIP creation. Directory memory grows with names and records, never with file contents.
#ifndef DACOEXEC_ZIP_ENCODER_HPP
#define DACOEXEC_ZIP_ENCODER_HPP
#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <dacoexec/deflate/encoder.hpp>
#include <dacoexec/detail/codec/encode_io.hpp>
#include <dacoexec/detail/support/crc32.hpp>
#include <dacoexec/detail/support/endian.hpp>
#include <dacoexec/detail/zip/wire.hpp>
#include <limits>
#include <optional>
#include <span>
#include <stop_token>
#include <string_view>
#include <utility>
#include <vector>

namespace dacoexec::zip {
struct encode_options
{
  limits limits_{};
  bool zip64_ = false;
};
}// namespace dacoexec::zip

namespace dacoexec::detail::zip {
inline void put16(std::span<std::byte> page, std::size_t position, std::uint16_t value)
{ std::ranges::copy(support::write_u16_le(value), page.subspan(position).begin()); }

inline void put32(std::span<std::byte> page, std::size_t position, std::uint32_t value)
{ std::ranges::copy(support::write_u32_le(value), page.subspan(position).begin()); }

inline void put64(std::span<std::byte> page, std::size_t position, std::uint64_t value)
{ std::ranges::copy(support::write_le(value), page.subspan(position).begin()); }

struct output_record
{
  std::string_view name_;
  dacoexec::zip::method method_;
  std::uint64_t offset_;
  bool wide_;
  std::uint32_t crc_{};
  std::uint64_t plain_{};
  std::uint64_t packed_{};

  // The local fields from version-needed through filename length are
  // shared with the directory. Use 1980-01-01 and an optional ZIP64 extra.
  void common(std::span<std::byte> record, bool central) const
  {
    put16(record, 0, wide_ ? version_45 : version_20);
    put16(record, common_at::flags, descriptor_flag);
    put16(record, common_at::method, static_cast<std::uint16_t>(method_));
    put16(record, common_at::date, dos_epoch);
    put32(record, common_at::crc, crc_);
    put32(record, common_at::packed, wide_ ? sentinel32 : static_cast<std::uint32_t>(packed_));
    put32(record, common_at::plain, wide_ ? sentinel32 : static_cast<std::uint32_t>(plain_));
    put16(record, common_at::name, static_cast<std::uint16_t>(name_.size()));
    if (wide_) { put16(record, common_at::extra, central ? wide_central_extra : wide_local_extra); }
  }

  void extra(std::span<std::byte> record, bool central) const
  {
    put16(record, 0, 1);
    put16(record, 2, central ? wide_central_extra - 4 : wide_local_extra - 4);
    put64(record, extra_at::plain, plain_);
    put64(record, extra_at::packed, packed_);
    if (central) { put64(record, extra_at::offset, offset_); }
  }

  void central(std::span<std::byte> record) const
  {
    put32(record, 0, central_signature);
    put16(record, central_at::version, wide_ ? version_45 : version_20);
    common(record.subspan(central_at::common), true);
    if (name_.back() == '/') { put32(record, central_at::attributes, directory_bit); }
    put32(record, central_at::local, wide_ ? sentinel32 : static_cast<std::uint32_t>(offset_));
    std::ranges::copy(std::as_bytes(std::span(name_)), record.subspan(central_size).begin());
    if (wide_) { extra(record.subspan(central_size + name_.size()), true); }
  }
};

template<encode_sink Sink> class archive_writer
{
  using outcome = codec::encode_result;
  dacoexec::zip::encode_options options_;
  encode_statistics stats_{};
  codec::encode_output<Sink> output_;
  std::stop_token stop_;
  std::vector<std::byte> directory_;
  bool active_ = true;

  auto write(bytes data) -> result<void>
  {
    if (stop_.stop_requested()) { return result<void>::success(); }
    return output_.write(data);
  }

  auto local(output_record const &item) -> result<void>
  {
    std::array<std::byte, local_size> header{};
    put32(header, 0, local_signature);
    item.common(std::span(header).subspan(4), false);
    auto status = write(header);
    if (status.has_value()) { status = write(std::as_bytes(std::span(item.name_))); }
    if (item.wide_ && status.has_value()) {
      std::array<std::byte, wide_local_extra> extra{};
      item.extra(extra, false);
      status = write(extra);
    }
    return status;
  }

  auto descriptor(output_record const &item) -> result<void>
  {
    std::array<std::byte, wide_descriptor_bytes> record{};
    put32(record, 0, descriptor_signature);
    put32(record, descriptor_at::crc, item.crc_);
    if (item.wide_) {
      put64(record, descriptor_at::packed, item.packed_);
      put64(record, descriptor_at::wide_plain, item.plain_);
      return write(record);
    }
    put32(record, descriptor_at::packed, static_cast<std::uint32_t>(item.packed_));
    put32(record, descriptor_at::plain, static_cast<std::uint32_t>(item.plain_));
    return write(std::span(record).first(descriptor_bytes));
  }

  auto store(output_record const &item, encode_source auto &read, std::uint64_t limit) -> result<void>
  {
    std::array<std::byte, codec::step_slice> page{};
    std::uint64_t total = 0;
    while (!stop_.stop_requested()) {
      codec::input_block block{ .limit_ = limit };
      auto const loaded = block.fill(read, page, total, stop_);
      if (!loaded.has_value()) { return loaded; }
      if (item.name_.back() == '/' && total != 0) {
        return result<void>::fail({ errc::invalid_argument, field::plain_size });
      }
      auto const sent = write(std::span(page).first(block.size_));
      if (!sent.has_value()) { return sent; }
      if (block.final_) { break; }
    }
    return result<void>::success();
  }

  auto compress(encode_source auto &read, std::uint64_t limit, std::uint64_t size_limit) -> result<void>
  {
    std::optional<failure> error;
    bool interrupted = false;
    auto emit = [&](bytes part) -> write_result {
      if (stop_.stop_requested()) {
        interrupted = true;
        return { .failed_ = true };
      }
      auto const sent = output_.write(part);
      if (!sent.has_value()) { error = *sent.error_if(); }
      return { .accepted_ = sent.has_value() ? part.size() : 0, .failed_ = !sent.has_value() };
    };
    auto const encoded =
      dacoexec::deflate::encode(read, emit, { .max_input_bytes_ = limit, .max_output_bytes_ = size_limit }, stop_);
    if (error) { return result<void>::fail(*error); }
    if (auto const *problem = encoded.error_if()) {
      if (!interrupted) { return result<void>::fail(*problem); }
    } else {
      stats_.blocks_ += encoded.value_if()->blocks_;
    }
    return result<void>::success();
  }

  auto payload(output_record &item, encode_source auto &source) -> result<void>
  {
    auto const begin = stats_.output_bytes_;
    auto const cap = options_.limits_.max_input_bytes_ - stats_.input_bytes_;
    auto const size_limit =
      item.wide_ ? std::numeric_limits<std::uint64_t>::max() : static_cast<std::uint64_t>(sentinel32 - 1U);
    auto const limit = std::min(size_limit, cap);
    auto read = [&](std::span<std::byte> output) -> read_result {
      auto page = output;
      auto const status = source(page);
      if (!status.failed_ && status.count_ <= output.size() && status.count_ <= limit - item.plain_) {
        item.crc_ = support::extend_crc32(item.crc_, output.first(status.count_));
        item.plain_ += status.count_;
        stats_.input_bytes_ += status.count_;
      }
      return status;
    };
    auto const written =
      item.method_ == dacoexec::zip::method::store ? store(item, read, limit) : compress(read, limit, size_limit);
    if (!written.has_value()) { return written; }
    item.packed_ = stats_.output_bytes_ - begin;
    return result<void>::success();
  }

  auto end(std::uint64_t offset) -> result<void>
  {
    if (options_.zip64_) {
      std::array<std::byte, wide_end_size + locator_size> wide{};
      put32(wide, 0, wide_end_signature);
      put64(wide, wide_at::size, wide_end_size - wide_at::version_made);
      put16(wide, wide_at::version_made, version_45);
      put16(wide, wide_at::version_needed, version_45);
      put64(wide, wide_at::disk_count, stats_.members_);
      put64(wide, wide_at::count, stats_.members_);
      put64(wide, wide_at::length, directory_.size());
      put64(wide, wide_at::directory, offset);
      put32(wide, wide_end_size, locator_signature);
      put64(wide, wide_end_size + locator_at::offset, stats_.output_bytes_);
      put32(wide, wide_end_size + locator_at::disks, 1);
      auto const sent = write(wide);
      if (!sent.has_value()) { return sent; }
    }
    std::array<std::byte, end_size> record{};
    put32(record, 0, end_signature);
    auto const count = options_.zip64_ ? sentinel16 : static_cast<std::uint16_t>(stats_.members_);
    put16(record, end_at::disk_count, count);
    put16(record, end_at::count, count);
    put32(record, end_at::length, options_.zip64_ ? sentinel32 : static_cast<std::uint32_t>(directory_.size()));
    put32(record, end_at::directory, options_.zip64_ ? sentinel32 : static_cast<std::uint32_t>(offset));
    return write(record);
  }

  [[nodiscard]] auto end_bytes() const noexcept -> std::size_t
  { return end_size + (options_.zip64_ ? wide_end_size + locator_size : 0); }

public:
  explicit archive_writer(Sink &sink, dacoexec::zip::encode_options options = {}, std::stop_token stop = {})
    : options_(options), output_(sink, options_.limits_.max_output_bytes_, stats_.output_bytes_), stop_(std::move(stop))
  {}

  archive_writer(archive_writer const &) = delete;
  auto operator=(archive_writer const &) -> archive_writer & = delete;
  archive_writer(archive_writer &&) = delete;
  auto operator=(archive_writer &&) -> archive_writer & = delete;
  ~archive_writer() = default;

  // Preserve the last accepted prefix independently of subsequent writes.
  // cppcheck-suppress returnByReference
  [[nodiscard]] auto progress() const noexcept -> encode_statistics { return stats_; }

  auto add(std::string_view name,
    encode_source auto &source,
    dacoexec::zip::method compression = dacoexec::zip::method::deflate) -> outcome
  {
    if (!active_) { return outcome::fail({ errc::invalid_state, field::session }); }
    active_ = false;
    if (stop_.stop_requested()) { return outcome::success(stats_); }
    if (name.empty() || name.size() > sentinel16 || name.find('\0') != std::string_view::npos
        || (name.back() == '/' && compression != dacoexec::zip::method::store)) {
      return outcome::fail({ errc::invalid_argument, field::name });
    }
    if (!supported(compression, 0)) { return outcome::fail({ errc::unsupported_coder, field::method }); }
    if (stats_.members_ >= options_.limits_.max_entries_) {
      return outcome::fail({ errc::capacity_exceeded, field::member_count });
    }
    auto const size = central_size + name.size() + (options_.zip64_ ? wide_central_extra : 0U);
    if (!contains_range(options_.limits_.max_metadata_bytes_, directory_.size(), size + end_bytes())
        || size > directory_.max_size() - directory_.size()) {
      return outcome::fail({ errc::capacity_exceeded, field::extra });
    }
    if (!options_.zip64_
        && (stats_.members_ >= sentinel16 || stats_.output_bytes_ >= sentinel32
            || !contains_range(sentinel32 - 1U, directory_.size(), size))) {
      return outcome::fail({ errc::numeric_overflow, field::payload_size });
    }
    output_record item{
      .name_ = name, .method_ = compression, .offset_ = stats_.output_bytes_, .wide_ = options_.zip64_
    };
    auto status = local(item);
    if (status.has_value() && !stop_.stop_requested()) { status = payload(item, source); }
    if (status.has_value() && !stop_.stop_requested()) { status = descriptor(item); }
    if (auto const *error = status.error_if()) { return outcome::fail(*error); }
    if (stop_.stop_requested()) { return outcome::success(stats_); }
    directory_.resize(directory_.size() + size);
    item.central(std::span(directory_).last(size));
    ++stats_.members_;
    active_ = true;
    auto completed = stats_;
    completed.status_ = encode_status::complete;
    return outcome::success(completed);
  }

  auto finish() -> outcome
  {
    if (!active_) { return outcome::fail({ errc::invalid_state, field::session }); }
    active_ = false;
    if (stop_.stop_requested()) { return outcome::success(stats_); }
    auto const offset = stats_.output_bytes_;
    if (!options_.zip64_ && offset >= sentinel32) {
      return outcome::fail({ errc::numeric_overflow, field::payload_size });
    }
    if (end_bytes() > options_.limits_.max_metadata_bytes_) {
      return outcome::fail({ errc::capacity_exceeded, field::extra });
    }
    auto status = write(directory_);
    if (status.has_value()) { status = end(offset); }
    if (auto const *error = status.error_if()) { return outcome::fail(*error); }
    if (!stop_.stop_requested()) { stats_.status_ = encode_status::complete; }
    return outcome::success(stats_);
  }
};
}// namespace dacoexec::detail::zip

namespace dacoexec::zip {
template<encode_sink Sink> using writer = detail::zip::archive_writer<Sink>;
}
#endif
