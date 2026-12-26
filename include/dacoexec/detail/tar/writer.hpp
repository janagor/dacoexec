//! Produce a forward-only ustar byte source for raw output or an existing compressor.
#ifndef DACOEXEC_DETAIL_TAR_WRITER_HPP
#define DACOEXEC_DETAIL_TAR_WRITER_HPP
#include <dacoexec/detail/codec/encode_io.hpp>
#include <dacoexec/detail/tar/wire.hpp>
#include <string>
#include <utility>

namespace dacoexec::tar {
struct file
{
  std::string_view name_;
  std::uint64_t size_;
  std::uint64_t modified_{};
  archive::kind kind_ = archive::kind::regular;
};

enum class compression : std::uint8_t { none, gzip, bzip2 };

struct encode_options
{
  limits limits_{};
  compression compression_ = compression::none;
  bool pax_ = false;
};

using next_file = result<std::optional<file>>;
template<class Source>
concept file_source = encode_source<Source> && requires(Source &source) {
  { source.next() } -> std::same_as<next_file>;
};
}// namespace dacoexec::tar

namespace dacoexec::detail::tar {
using dacoexec::tar::file;
using dacoexec::tar::encode_options;

struct path
{
  std::string_view name_;
  std::string_view prefix_;
};

inline auto split_name(std::string_view name) noexcept -> std::optional<path>
{
  if (name.size() <= mode) { return path{ .name_ = name, .prefix_ = {} }; }
  auto const split = name.rfind('/', std::min(prefix_size, name.size() - 2));
  if (split == name.npos || split == 0 || name.size() - split - 1 > mode) { return {}; }
  return path{ .name_ = name.substr(split + 1), .prefix_ = name.substr(0, split) };
}

inline auto make_header(path parts, header_info const &info) noexcept -> block
{
  auto const &[size, modified, type] = info;
  block raw{};
  std::ranges::copy(parts.name_, raw.begin());
  std::ranges::copy(parts.prefix_, std::span(raw).subspan(prefix_at).begin());
  std::ranges::copy(magic, std::span(raw).subspan(magic_at).begin());
  auto const write = [&raw](std::size_t offset, std::uint64_t value, std::size_t digits = octal_base - 1) -> void {
    while (digits) {
      raw.at(offset + --digits) = static_cast<char>('0' + (value & (octal_base - 1)));
      value >>= 3U;
    }
  };
  constexpr unsigned directory_mode = 0755;
  constexpr unsigned regular_mode = 0644;
  write(mode, type == '5' ? directory_mode : regular_mode);
  for (auto const offset : { uid, gid, major_at, minor_at }) { write(offset, 0); }
  write(size_at, size, numeric_size - 1);
  write(time_at, modified, numeric_size - 1);
  raw.at(type_at) = type;
  constexpr std::size_t checksum_digits = 6;
  write(checksum_at, checksum(raw), checksum_digits);
  raw.at(type_at - 1) = ' ';
  return raw;
}

// Include both the length prefix itself and the final newline in each record.
inline auto append_record(std::string &body, std::string_view key, std::string_view value, std::size_t limit)
  -> result<void>
{
  auto const other = key.size() + value.size() + 3;
  auto length = other + 1;
  for (;;) {
    auto const digits = std::to_string(length);
    if (length == other + digits.size()) {
      if (length > limit) { return result<void>::fail({ errc::capacity_exceeded, field::extra }); }
      body.append(digits).append(" ").append(key).append("=").append(value).append("\n");
      return result<void>::success();
    }
    length = other + digits.size();
  }
}

inline auto describe(std::string &wire, file member, encode_options const &options) -> result<void>
{
  if (member.name_.empty() || member.name_.find('\0') != member.name_.npos) {
    return result<void>::fail({ errc::invalid_argument, field::name });
  }
  if (member.name_.size() > std::min(limits{}.max_name_bytes_, options.limits_.max_name_bytes_)) {
    return result<void>::fail({ errc::capacity_exceeded, field::name });
  }
  bool const directory = member.kind_ == archive::kind::directory;
  if ((directory && (member.size_ != 0U)) || (!directory && member.kind_ != archive::kind::regular)) {
    return result<void>::fail({ errc::invalid_argument, field::method });
  }
  auto parts = split_name(member.name_);
  std::string pax;
  auto const limit = options.limits_.max_pax_record_bytes_;
  if (!parts) {
    if (!options.pax_) { return result<void>::fail({ errc::capacity_exceeded, field::name }); }
    auto const added = append_record(pax, "path", member.name_, limit);
    if (!added.has_value()) { return added; }
    parts = path{ .name_ = "PaxFile", .prefix_ = {} };
  }
  auto const extend = [&](std::uint64_t &number, std::string_view keyword) -> result<void> {
    if (number <= octal_max) { return result<void>::success(); }
    if (!options.pax_) { return result<void>::fail({ errc::capacity_exceeded, field::integer }); }
    auto const added = append_record(pax, keyword, std::to_string(number), limit);
    number = 0;
    return added;
  };
  auto const size = extend(member.size_, "size");
  if (!size.has_value()) { return size; }
  auto const stamp = extend(member.modified_, "mtime");
  if (!stamp.has_value()) { return stamp; }
  auto const append = [&](block const &header) -> void { wire.append(header.data(), header.size()); };
  if (!pax.empty()) {
    append(make_header({ .name_ = "PaxHeader", .prefix_ = {} }, { .size_ = pax.size(), .time_ = 0, .type_ = 'x' }));
    wire.append(pax);
    wire.append(padding(pax.size()), '\0');
  }
  append(make_header(*parts, { .size_ = member.size_, .time_ = member.modified_, .type_ = directory ? '5' : '0' }));
  return result<void>::success();
}

template<class Source> class stream
{
  std::reference_wrapper<Source> source_;
  encode_options options_;
  std::stop_token stop_;
  std::string header_;
  std::size_t offset_{};
  bool finished_{};
  bool reading_{};
  std::uint64_t left_{};
  std::size_t padding_{};
  std::uint64_t extent_{};
  std::uint64_t metadata_{};
  std::uint64_t declared_{};

  auto reserve(std::uint64_t extra, std::uint64_t length) noexcept -> result<void>
  {
    auto const &policy = options_.limits_;
    if (extra > policy.max_metadata_bytes_ - metadata_) {
      return result<void>::fail({ errc::capacity_exceeded, field::extra });
    }
    metadata_ += extra;
    for (auto const amount : { extra, length }) {
      auto const moved = codec::advance_count(extent_, amount, field::payload_size);
      if (!moved.has_value()) { return moved; }
    }
    if (extent_ > policy.max_archive_bytes_) {
      return result<void>::fail({ errc::output_limit_exceeded, field::payload_size });
    }
    return result<void>::success();
  }

  auto next() -> result<void>
  {
    header_.clear();
    offset_ = 0;
    auto const supplied = source_.get().next();
    if (auto const *error = supplied.error_if()) { return result<void>::fail(*error); }
    auto const &item = *supplied.value_if();
    if (!item) {
      finished_ = true;
      header_.resize(2 * block_size);
      return reserve(header_.size(), 0);
    }
    auto const &policy = options_.limits_;
    if (members_ >= policy.max_entries_) {
      return result<void>::fail({ errc::capacity_exceeded, field::member_count });
    }
    if (item->size_ > policy.max_entry_bytes_ || item->size_ > policy.max_input_bytes_ - declared_) {
      return result<void>::fail({ errc::input_limit_exceeded, field::input });
    }
    auto const made = describe(header_, *item, options_);
    if (!made.has_value()) { return made; }
    left_ = item->size_;
    declared_ += left_;
    padding_ = padding(left_);
    reading_ = item->kind_ == archive::kind::regular;
    ++members_;
    return reserve(header_.size() + padding_, left_);
  }

  auto fail(failure const &error) noexcept -> read_result
  {
    error_ = error;
    return { .failed_ = true };
  }

  auto payload(std::span<std::byte> page) -> read_result
  {
    auto const offered = left_ < page.size() ? static_cast<std::size_t>(left_) + 1 : page.size();
    auto space = page.first(offered);
    auto const read = source_.get()(space);
    if (read.failed_) { return fail({ errc::io_error, field::input }); }
    if (read.count_ > offered || (!read.count_ && !read.final_)) {
      return fail({ errc::invalid_argument, field::input });
    }
    if (read.count_ > left_ || (read.final_ && read.count_ != left_)) {
      return fail({ errc::invalid_argument, field::member_size });
    }
    reading_ = !read.final_;
    left_ -= read.count_;
    consumed_ += read.count_;
    return { .count_ = read.count_ };
  }

public:
  std::optional<failure> error_;
  std::uint64_t consumed_{};
  std::uint64_t members_{};

  stream(Source &source, encode_options options, std::stop_token stop)
    : source_(source), options_(options), stop_(std::move(stop))
  {}

  [[nodiscard]] auto stop_token() const noexcept -> std::stop_token const & { return stop_; }

  auto operator()(std::span<std::byte> page) -> read_result
  {
    for (;;) {
      if (offset_ < header_.size()) {
        auto const count = std::min(page.size(), header_.size() - offset_);
        std::ranges::copy(std::as_bytes(std::span(header_)).subspan(offset_, count), page.begin());
        offset_ += count;
        return { .count_ = count, .final_ = finished_ && offset_ == header_.size() };
      }
      if (finished_ || stop_.stop_requested()) { return { .final_ = true }; }
      if (reading_) {
        auto const read = payload(page);
        if (read.failed_ || read.count_ != 0) { return read; }
        continue;
      }
      if (padding_ != 0U) {
        auto const count = std::min(padding_, page.size());
        std::ranges::fill(page.first(count), std::byte{});
        padding_ -= count;
        return { .count_ = count };
      }
      auto const advanced = next();
      if (auto const *error = advanced.error_if()) { return fail(*error); }
    }
  }
};
}// namespace dacoexec::detail::tar
#endif
