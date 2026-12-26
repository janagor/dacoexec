//! Enumerate central records without retaining caller pages or allocating an index.
#ifndef DACOEXEC_DETAIL_ZIP_INDEX_HPP
#define DACOEXEC_DETAIL_ZIP_INDEX_HPP
#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <dacoexec/archive.hpp>
#include <dacoexec/decoder.hpp>
#include <dacoexec/detail/zip/wire.hpp>
#include <optional>
#include <span>

namespace dacoexec::zip {
enum class index_status : std::uint8_t { entry, yielded, done, cancelled };
}

namespace dacoexec::detail::zip {
using dacoexec::zip::index_status;
using index_result = result<index_status>;

class directory
{
  friend class entry_reader;
  enum class phase : std::uint8_t { idle, tail, restore_tail, scan, locator, wide_end, central, fields };
  phase phase_ = phase::idle;
  std::uint64_t extent_{};
  dacoexec::zip::limits limits_{};
  // Reuse the tail page for the largest possible name and extra field pair.
  std::array<std::byte, variable_fields_size> data_{};
  std::array<std::byte, central_size> header_{};
  // ZIP64 records can lie outside the search window. Preserve the tail
  // while validating a candidate so a false positive can be skipped.
  std::array<std::byte, wide_end_size> wide_record_{};
  support::range_request tail_{};
  std::optional<failure> rejected_;
  support::range_request read_{};
  std::size_t candidate_{};
  std::uint64_t end_{};
  std::uint64_t directory_{};
  std::uint64_t length_{};
  std::uint64_t count_{};
  std::uint64_t next_{};
  std::uint64_t position_{};
  dacoexec::zip::entry current_{};

  static auto more() noexcept -> index_result { return index_result::success(index_status::yielded); }

  [[nodiscard]] auto invalid(field what) const noexcept -> index_result
  { return index_result::fail(at_byte(errc::invalid_archive, what, read_.offset_)); }

  auto start(std::uint64_t boundary) noexcept -> index_result
  {
    if (directory_ > boundary || length_ != boundary - directory_ || count_ > length_ / (central_size + 1)
        || (count_ == 0 && length_ != 0)) {
      return invalid(field::payload_size);
    }
    if (count_ > limits_.max_entries_) { return index_result::fail({ errc::capacity_exceeded, field::member_count }); }
    if (extent_ - directory_ > limits_.max_metadata_bytes_) {
      return index_result::fail({ errc::capacity_exceeded, field::extra });
    }
    position_ = directory_;
    phase_ = phase::central;
    read_ = { .offset_ = position_, .size_ = central_size };
    return more();
  }

  // Revisit only the central records to find physical neighbours of a
  // selected entry. Directory order need not match local header order.
  auto reopen(dacoexec::zip::entry const &item, dacoexec::zip::limits const &policy) noexcept -> index_result
  {
    limits_ = policy;
    extent_ = item.archive_size_;
    directory_ = item.directory_offset_;
    length_ = item.directory_end_ - directory_;
    count_ = item.member_count_;
    candidate_ = 0;
    next_ = 0;
    read_ = { .offset_ = directory_ };
    return start(item.directory_end_);
  }

  [[nodiscard]] auto possible_locator(bytes tail, std::size_t position) const noexcept -> bool
  {
    if (end_ < locator_size + wide_end_size) { return false; }
    // With a nearly full comment the locator can be outside the search page.
    return position < locator_size || u32(tail, position - locator_size) == locator_signature;
  }

  auto scan() noexcept -> index_result
  {
    auto const tail = bytes(data_).first(read_.size_);
    for (std::size_t scanned = 0; scanned < codec::step_slice && candidate_ != 0; ++scanned) {
      auto const pos = --candidate_;
      auto const candidate = tail.subspan(pos);
      if (u32(candidate, 0) != end_signature || u16(candidate, end_at::comment) != candidate.size() - end_size) {
        continue;
      }
      end_ = read_.offset_ + pos;
      count_ = u16(candidate, end_at::count);
      length_ = u32(candidate, end_at::length);
      directory_ = u32(candidate, end_at::directory);
      // ZIP32 permits exactly 65,535 entries. At that boundary the
      // physical directory extent distinguishes a classic end from ZIP64.
      auto const wide = length_ == sentinel32 || directory_ == sentinel32;
      // A signature embedded in the comment is not an end record.
      auto const classic = !wide && directory_ + length_ == end_;
      if (!classic && !possible_locator(tail, pos)) { continue; }
      if (u32(candidate, end_at::disks) != 0 || u16(candidate, end_at::disk_count) != count_) {
        return index_result::fail(at_byte(errc::unsupported_coder, field::member_count, end_ + 4));
      }
      if (classic) { return start(end_); }
      phase_ = phase::locator;
      read_ = { .offset_ = end_ - locator_size, .size_ = locator_size };
      return more();
    }
    if (candidate_ == 0) { return rejected_ ? index_result::fail(*rejected_) : invalid(field::signature); }
    return more();
  }

  auto locator() noexcept -> index_result
  {
    if (u32(wide_record_, 0) != locator_signature) { return invalid(field::signature); }
    if (u32(wide_record_, locator_at::disk) != 0 || u32(wide_record_, locator_at::disks) != 1) {
      return index_result::fail({ errc::unsupported_coder, field::member_count });
    }
    auto const offset = u64(wide_record_, locator_at::offset);
    if (offset != read_.offset_ - wide_end_size) { return invalid(field::payload_size); }
    read_ = { .offset_ = offset, .size_ = wide_end_size };
    phase_ = phase::wide_end;
    return more();
  }

  auto wide_end() noexcept -> index_result
  {
    if (u32(wide_record_, 0) != wide_end_signature
        || u64(wide_record_, wide_at::size) != wide_end_size - wide_at::version_made) {
      return invalid(field::signature);
    }
    if (u64(wide_record_, wide_at::disks) != 0
        || u64(wide_record_, wide_at::disk_count) != u64(wide_record_, wide_at::count)) {
      return index_result::fail({ errc::unsupported_coder, field::member_count });
    }
    if ((count_ != sentinel16 && count_ != u64(wide_record_, wide_at::count))
        || (length_ != sentinel32 && length_ != u64(wide_record_, wide_at::length))
        || (directory_ != sentinel32 && directory_ != u64(wide_record_, wide_at::directory))) {
      return invalid(field::payload_size);
    }
    count_ = u64(wide_record_, wide_at::count);
    length_ = u64(wide_record_, wide_at::length);
    directory_ = u64(wide_record_, wide_at::directory);
    return start(read_.offset_);
  }

  auto central() noexcept -> index_result
  {
    if (u32(header_, 0) != central_signature) { return invalid(field::signature); }
    auto const name = u16(header_, central_at::name);
    auto const fields = static_cast<std::size_t>(name) + u16(header_, central_at::extra);
    auto const length = central_size + fields + u16(header_, central_at::comment);
    auto const remaining = directory_ + length_ - position_;
    if (name == 0 || length > remaining) { return invalid(field::name); }
    auto const following = count_ - next_ - 1;
    if (following > (remaining - length) / (central_size + 1) || (following == 0 && length != remaining)) {
      return invalid(field::payload_size);
    }
    read_ = { .offset_ = position_ + central_size, .size_ = fields };
    position_ += length;
    phase_ = phase::fields;
    return more();
  }

  auto fields() noexcept -> index_result
  {
    auto const name = bytes(data_).first(u16(header_, central_at::name));
    auto const method = static_cast<dacoexec::zip::method>(u16(header_, central_at::method));
    auto const flags = u16(header_, central_at::flags);
    if (!supported(method, flags)) {
      return index_result::fail(
        at_byte(errc::unsupported_coder, field::method, read_.offset_ - central_size + central_at::flags));
    }
    sizes record{ .plain_ = u32(header_, central_at::plain),
      .packed_ = u32(header_, central_at::packed),
      .offset_ = u32(header_, central_at::local),
      .disk_ = u16(header_, central_at::disk) };
    auto const wide = record.wide();
    if (!record.expand(bytes(data_).subspan(name.size(), u16(header_, central_at::extra)))) {
      return invalid(field::extra);
    }
    if (record.disk_ != 0) { return index_result::fail({ errc::unsupported_coder, field::member_count }); }
    if (!contains_range(directory_, record.offset_, local_size)
        || !contains_range(directory_, record.offset_ + local_size, record.packed_)
        || (method == dacoexec::zip::method::store && record.plain_ != record.packed_)) {
      return invalid(field::payload_size);
    }
    auto const attributes = u32(header_, central_at::attributes);
    auto const unix_kind = (u16(header_, central_at::version) >> 8U) == 3 ? (attributes >> 28U) : 0U;
    if (unix_kind != 0 && unix_kind != 4 && unix_kind != regular_mode) {
      return index_result::fail({ errc::unsupported_coder, field::method });
    }
    auto const is_directory = name.back() == std::byte{ '/' } || (attributes & directory_bit) != 0 || unix_kind == 4;
    if (is_directory && record.plain_ != 0) { return invalid(field::plain_size); }
    current_ = { .info_ = { .name_ = name,
                   .index_ = next_,
                   .size_ = record.plain_,
                   .compressed_size_ = record.packed_,
                   .modified_ = archive::timestamp{ .value_ = u32(header_, central_at::modified),
                     .format_ = archive::timestamp_format::dos },
                   .kind_ = is_directory ? archive::kind::directory : archive::kind::regular },
      .local_offset_ = record.offset_,
      .directory_offset_ = directory_,
      .directory_end_ = directory_ + length_,
      .archive_size_ = extent_,
      .member_count_ = count_,
      .crc_ = u32(header_, central_at::crc),
      .flags_ = flags,
      .method_ = method,
      .wide_sizes_ = wide };
    ++next_;
    phase_ = phase::central;
    read_ = { .offset_ = position_, .size_ = central_size };
    return index_result::success(index_status::entry);
  }

  auto advance(archive::range_source auto &source) noexcept -> index_result
  {
    if (phase_ == phase::scan) { return scan(); }
    if (phase_ == phase::central) {
      if (next_ == count_) { return index_result::success(index_status::done); }
      if (central_size > directory_ + length_ - position_) { return invalid(field::payload_size); }
    }
    auto destination = phase_ == phase::central ? std::span<std::byte>(header_) : std::span<std::byte>(data_);
    if (phase_ == phase::locator || phase_ == phase::wide_end) { destination = wide_record_; }
    auto const status = read_.advance(source, extent_, destination);
    if (auto const *error = status.error_if()) { return index_result::fail(*error); }
    if (!*status.value_if()) { return more(); }
    switch (phase_) {
    case phase::tail:
      tail_ = read_;
      phase_ = phase::scan;
      candidate_ = read_.size_ - end_size + 1;
      return more();
    case phase::restore_tail:
      phase_ = phase::scan;
      return more();
    case phase::locator:
      return locator();
    case phase::wide_end:
      return wide_end();
    case phase::central:
      return central();
    case phase::fields:
      return fields();
    default:
      return index_result::fail({ errc::invalid_state, field::session });
    }
  }

public:
  directory() = default;
  directory(directory const &) = delete;
  auto operator=(directory const &) -> directory & = delete;
  directory(directory &&) = delete;
  auto operator=(directory &&) -> directory & = delete;
  ~directory() = default;

  auto reset(std::uint64_t extent, dacoexec::zip::limits const &policy = {}) noexcept -> result<void>
  {
    phase_ = phase::idle;
    current_ = {};
    rejected_.reset();
    next_ = 0;
    if (extent > policy.max_input_bytes_) { return result<void>::fail({ errc::input_limit_exceeded, field::input }); }
    if (extent < end_size) { return result<void>::fail(at_byte(errc::truncated_archive, field::signature, extent)); }
    limits_ = policy;
    extent_ = extent;
    auto const size = static_cast<std::size_t>(std::min<std::uint64_t>(extent, end_size + sentinel16));
    read_ = { .offset_ = extent - size, .size_ = size };
    phase_ = phase::tail;
    return result<void>::success();
  }

  auto step(archive::range_source auto &source, work_quota work) noexcept -> index_result
  {
    if (phase_ == phase::idle) { return index_result::fail({ errc::invalid_state, field::session }); }
    if (work == 0) {
      phase_ = phase::idle;
      return index_result::fail({ errc::invalid_argument, field::work });
    }
    while (work-- != 0) {
      // A plausible end record in a comment must not hide an earlier one.
      // Keep searching until the first complete central record is available.
      auto const searching = next_ == 0 && candidate_ != 0 && phase_ != phase::tail && phase_ != phase::restore_tail;
      auto const reading_fields = phase_ == phase::fields;
      auto const status = advance(source);
      if (searching && candidate_ != 0 && !status.has_value()) {
        auto const &error = *status.error_if();
        if (error.code_ == errc::invalid_archive || error.code_ == errc::unsupported_coder) {
          rejected_ = error;
          read_ = tail_;
          // Variable fields use the search buffer. Restore it only on a
          // rejected first record, preserving the backward scan position.
          if (reading_fields) { read_.filled_ = 0; }
          phase_ = reading_fields ? phase::restore_tail : phase::scan;
          continue;
        }
      }
      if (!status.has_value() || *status.value_if() == index_status::done) {
        phase_ = phase::idle;
        return status;
      }
      if (*status.value_if() == index_status::entry) { return status; }
    }
    return more();
  }

  auto cancel() noexcept -> index_result
  {
    if (phase_ == phase::idle) { return index_result::fail({ errc::invalid_state, field::session }); }
    phase_ = phase::idle;
    return index_result::success(index_status::cancelled);
  }

  [[nodiscard]] auto current() const noexcept -> dacoexec::zip::entry const & { return current_; }

  [[nodiscard]] auto progress() const noexcept -> std::uint64_t { return next_; }
};
}// namespace dacoexec::detail::zip

namespace dacoexec::zip {
using index = detail::zip::directory;
}
#endif
