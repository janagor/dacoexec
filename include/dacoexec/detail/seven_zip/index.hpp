//! Seekable 7z index with bounded encoded-header expansion and validated file mapping.
#ifndef DACOEXEC_DETAIL_SEVEN_ZIP_INDEX_HPP
#define DACOEXEC_DETAIL_SEVEN_ZIP_INDEX_HPP
#include <dacoexec/detail/seven_zip/files.hpp>
#include <dacoexec/detail/seven_zip/payload.hpp>
#include <dacoexec/detail/seven_zip/streams.hpp>
#include <dacoexec/detail/seven_zip/wire.hpp>// IWYU pragma: export

namespace dacoexec::detail::seven_zip {
// NOLINTBEGIN(cppcoreguidelines-avoid-magic-numbers,readability-magic-numbers) 7z wire values.
struct budgets
{
  std::uint64_t extent_{};
  std::uint64_t header_{};
  std::uint64_t expanded_{};
  std::uint64_t total_{};
  unsigned files_{};
  unsigned folders_{};
};

// NOLINTEND(cppcoreguidelines-avoid-magic-numbers,readability-magic-numbers)
}// namespace dacoexec::detail::seven_zip

namespace dacoexec::seven_zip {
class entry
{
  friend class detail::seven_zip::directory;
  friend class detail::seven_zip::reader;
  archive::entry info_{};
  detail::seven_zip::budgets sizes_{};
  detail::seven_zip::folder folder_{};
  std::span<detail::seven_zip::part const> parts_;
  unsigned selected_{};

public:
  [[nodiscard]] auto info() const noexcept -> archive::entry const & { return info_; }

  [[nodiscard]] auto solid() const noexcept -> bool { return parts_.size() > 1; }

  [[nodiscard]] auto compression() const noexcept -> method { return folder_.method_; }

  [[nodiscard]] auto filters() const noexcept -> xz::filters { return folder_.filters_; }

  [[nodiscard]] auto folder_bytes() const noexcept -> std::uint64_t { return folder_.plain_; }

  [[nodiscard]] auto workspace_size() const noexcept -> std::size_t
  { return detail::seven_zip::workspace(folder_.dictionary()); }

  [[nodiscard]] auto packed_crc() const noexcept -> std::optional<std::uint32_t> { return folder_.packed_crc_; }

  [[nodiscard]] auto folder_crc() const noexcept -> std::optional<std::uint32_t> { return folder_.plain_crc_; }

  [[nodiscard]] auto file_crc() const noexcept -> std::optional<std::uint32_t>
  { return parts_.empty() ? std::nullopt : parts_.subspan(selected_).front().crc_; }
};
}// namespace dacoexec::seven_zip

namespace dacoexec::detail::seven_zip {
// NOLINTBEGIN(cppcoreguidelines-avoid-magic-numbers,readability-magic-numbers) 7z wire values.
constexpr auto pending() noexcept -> index_result { return index_result::success(index_status::yielded); }

constexpr auto done() noexcept -> index_result { return index_result::success(index_status::done); }

class directory
{
  enum class stage : std::uint8_t { idle, prefix, header, expand, properties, main, files, validate, entries };
  stage next_ = stage::idle;
  limits policy_{};
  budgets sizes_{};
  storage memory_;
  std::array<std::byte, prefix_size> prefix_{};
  support::range_request read_{};
  std::uint32_t checksum_{};
  std::uint64_t end_{};
  codec::session state_{};
  payload body_;
  streams streams_{};
  files files_{};
  cursor input_{};
  cursor names_{};
  std::array<std::byte, name_capacity> name_{};
  unsigned validated_{};
  unsigned file_{};
  unsigned empty_{};
  unsigned folder_{};
  unsigned stream_{};
  dacoexec::seven_zip::entry current_{};

  auto prefix(archive::range_source auto &source) noexcept -> index_result
  {
    auto const ready = read_.advance(source, sizes_.extent_, prefix_);
    if (auto const *bad = ready.error_if()) { return index_result::fail(*bad); }
    if (!*ready.value_if()) { return pending(); }
    auto const data = bytes(prefix_);
    if (!std::ranges::equal(data.first(signature.size()), signature)) {
      return index_result::fail(at_byte(errc::invalid_archive, field::signature, 0));
    }
    if (data.subspan(6).front() != std::byte{}) {
      return index_result::fail(at_byte(errc::unsupported_coder, field::flags, 6));
    }
    if (support::crc32(data.subspan(12)) != support::read_u32_le(data.subspan<8, 4>())) {
      return index_result::fail(at_byte(errc::checksum_mismatch, field::header_checksum, 8));
    }
    auto const offset = support::read_le<std::uint64_t>(data.subspan<12, 8>());
    sizes_.header_ = support::read_le<std::uint64_t>(data.subspan<20, 8>());
    if (offset > sizes_.extent_ - prefix_size) {
      return index_result::fail(at_byte(errc::truncated_archive, field::input, 12));
    }
    end_ = prefix_size + offset;
    if (sizes_.header_ != sizes_.extent_ - end_) {
      auto const code = sizes_.header_ > sizes_.extent_ - end_ ? errc::truncated_archive : errc::invalid_archive;
      return index_result::fail(at_byte(code, field::payload_size, 20));
    }
    if (sizes_.header_ > policy_.max_header_bytes_) {
      return index_result::fail(at_byte(errc::capacity_exceeded, field::extra, 20));
    }
    read_ = { .offset_ = end_, .size_ = static_cast<std::size_t>(sizes_.header_) };
    checksum_ = 0;
    next_ = stage::header;
    return pending();
  }

  auto plain(bytes header, std::uint64_t position) noexcept -> index_result
  {
    input_ = { .rest_ = header, .position_ = position, .error_ = std::nullopt };
    input_.expect(id::header);
    next_ = input_.accept(id::archive_properties) ? stage::properties : stage::main;
    streams_.count_ = streams_.entries_ = 0;
    streams_.total_ = 0;
    return pending();
  }

  auto encoded(bytes header) noexcept -> index_result
  {
    cursor input{ .rest_ = header, .position_ = end_, .error_ = std::nullopt };
    input.expect(id::encoded);
    streams_.read(input, policy_, end_, true);
    input.finish();
    if (input.error_) { return index_result::fail(*input.error_); }
    auto const &item = streams_.folders_.front();
    if (item.packed_ > policy_.max_header_bytes_ - sizes_.header_) {
      return index_result::fail({ errc::capacity_exceeded, field::extra });
    }
    sizes_.header_ += item.packed_;
    sizes_.expanded_ = item.plain_;
    end_ = item.offset_;
    auto const scratch = memory_.subspan(static_cast<std::size_t>(sizes_.expanded_));
    auto const started = body_.start(sizes_.extent_, item, std::span(streams_.parts_).first(1), 0, scratch);
    if (auto const *bad = started.error_if()) { return index_result::fail(*bad); }
    state_.reset();
    next_ = stage::expand;
    return pending();
  }

  auto header(archive::range_source auto &source) noexcept -> index_result
  {
    auto const before = read_.filled_;
    auto const ready = read_.advance(source, sizes_.extent_, memory_);
    if (auto const *bad = ready.error_if()) { return index_result::fail(*bad); }
    checksum_ = support::extend_crc32(checksum_, memory_.subspan(before, read_.filled_ - before));
    if (!*ready.value_if()) { return pending(); }
    if (checksum_ != support::read_u32_le(bytes(prefix_).subspan<28, 4>())) {
      return index_result::fail(at_byte(errc::checksum_mismatch, field::header_checksum, 28));
    }
    if (read_.size_ == 0) {
      return end_ == prefix_size ? done() : index_result::fail({ errc::invalid_archive, field::extra });
    }
    auto const data = bytes(memory_).first(read_.size_);
    if (data.front() == static_cast<std::byte>(id::encoded)) { return encoded(data); }
    return plain(data, end_);
  }

  auto expand(archive::range_source auto &source) noexcept -> index_result
  {
    auto const data = memory_.first(static_cast<std::size_t>(sizes_.expanded_));
    codec::step_io pages{ .state_ = state_,
      .input_ = {},
      .output_ = data.subspan(static_cast<std::size_t>(state_.progress_.delivered_bytes_)) };
    auto const step = body_.advance(source, pages);
    if (auto const *bad = step.error_if()) { return index_result::fail(*bad); }
    if (*step.value_if() == step_status::need_output) {
      return index_result::fail({ errc::invalid_payload, field::plain_size });
    }
    if (*step.value_if() == step_status::done) { return plain(data, maximum); }
    return pending();
  }

  auto main_streams() noexcept -> index_result
  {
    if (input_.accept(id::additional)) { return index_result::fail({ errc::unsupported_coder, field::extra }); }
    if (input_.accept(id::main)) {
      streams_.read(input_, policy_, end_, false);
      if (streams_.packed_start_ != prefix_size) { input_.fail(field::input); }
    } else if (end_ != prefix_size) {
      input_.fail(field::payload_size);
    }
    if (input_.accept(id::files)) {
      files_.start(input_, policy_);
      next_ = stage::files;
      return pending();
    }
    input_.expect(id::end);
    input_.finish();
    if (streams_.entries_ != 0) { input_.fail(field::member_count); }
    return done();
  }

  auto property() noexcept -> index_result
  {
    auto const key = input_.byte();
    if (key != id::end) {
      cursor part{ .rest_ = input_.blob(), .position_ = maximum, .error_ = std::nullopt };
      if (input_.good()) { files_.parse(part, key); }
      if (part.error_) { return index_result::fail(*part.error_); }
      return pending();
    }
    input_.expect(id::end);
    input_.finish();
    if (files_.count_ - files_.empty_ != streams_.entries_) { input_.fail(field::member_count); }
    sizes_.total_ = streams_.total_;
    sizes_.files_ = files_.count_;
    sizes_.folders_ = streams_.count_;
    names_ = { .rest_ = files_.names_, .position_ = maximum, .error_ = std::nullopt };
    validated_ = empty_ = folder_ = stream_ = 0;
    next_ = stage::validate;
    return pending();
  }

  auto present() noexcept -> index_result
  {
    auto const validating = next_ == stage::validate;
    if ((validating ? validated_ : file_) == files_.count_) {
      if (next_ == stage::entries) { return done(); }
      names_.finish();
      if (names_.error_) { return index_result::fail(*names_.error_); }
      names_.rest_ = files_.names_;
      next_ = stage::entries;
      return pending();
    }
    bytes name;
    if (files_.seen_.test(id::name)) {
      name = read_name(names_, storage(name_).first(policy_.max_name_bytes_));
      if (names_.error_) { return index_result::fail(*names_.error_); }
    }
    if (validating) {
      ++validated_;
      return pending();
    }
    current_ = {};
    current_.sizes_ = sizes_;
    auto &info = current_.info_;
    info.index_ = file_;
    info.modified_ = files_.modified_.at(file_);
    info.name_ = name;
    if (!files_.no_stream_.empty() && marked(files_.no_stream_, file_)) {
      auto const regular = !files_.regular_.empty() && marked(files_.regular_, empty_);
      ++empty_;
      info.kind_ = regular ? archive::kind::regular : archive::kind::directory;
      info.size_ = info.compressed_size_ = 0;
    } else {
      auto const &item = streams_.folders_.at(folder_);
      current_.folder_ = item;
      current_.parts_ = std::span(streams_.parts_).subspan(item.first_, item.count_);
      current_.selected_ = stream_ - item.first_;
      info.size_ = streams_.parts_.at(stream_).size_;
      if (item.count_ == 1) { info.compressed_size_ = item.packed_; }
      ++stream_;
      if (stream_ == item.first_ + item.count_) { ++folder_; }
    }
    ++file_;
    return index_result::success(index_status::entry);
  }

  auto advance(archive::range_source auto &source) noexcept -> index_result
  {
    switch (next_) {
    case stage::prefix:
      return prefix(source);
    case stage::header:
      return header(source);
    case stage::expand:
      return expand(source);
    case stage::properties:
      if (input_.accept(id::end)) {
        next_ = stage::main;
      } else {
        static_cast<void>(input_.byte());
        static_cast<void>(input_.blob());
      }
      return pending();
    case stage::main:
      return main_streams();
    case stage::files:
      return property();
    case stage::validate:
    case stage::entries:
      return present();
    case stage::idle:
      return index_result::fail({ errc::invalid_state, field::session });
    }
    return index_result::fail({ errc::invalid_state, field::session });
  }

public:
  [[nodiscard]] static constexpr auto workspace_size(limits policy = {}) noexcept -> std::size_t
  {
    auto const scratch = workspace(policy.max_dictionary_bytes_);
    if (!valid(policy) || (policy.max_dictionary_bytes_ >= lzma::minimum_dictionary && scratch == 0)) { return 0; }
    if (scratch > std::numeric_limits<std::size_t>::max() - policy.max_expanded_header_bytes_) { return 0; }
    return std::max(policy.max_header_bytes_, policy.max_expanded_header_bytes_ + scratch);
  }

  auto reset(std::uint64_t extent, limits policy, storage memory) noexcept -> status
  {
    next_ = stage::idle;
    current_ = {};
    input_ = {};
    file_ = 0;
    if (!valid(policy)) { return status::fail({ errc::invalid_argument, field::limits }); }
    if (extent > policy.max_input_bytes_) { return status::fail({ errc::input_limit_exceeded, field::input }); }
    if (extent < prefix_size) { return status::fail(at_byte(errc::truncated_archive, field::input, extent)); }
    auto const size = workspace_size(policy);
    if (size == 0 && (policy.max_header_bytes_ != 0 || policy.max_expanded_header_bytes_ != 0)) {
      return status::fail({ errc::numeric_overflow, field::workspace });
    }
    if (memory.size() < size) { return status::fail({ errc::capacity_exceeded, field::workspace }); }
    policy_ = policy;
    memory_ = memory.first(size);
    sizes_ = { .extent_ = extent };
    next_ = stage::prefix;
    read_ = { .size_ = prefix_size };
    return status::success();
  }

  auto step(archive::range_source auto &source, work_quota work) noexcept -> index_result
  {
    if (next_ == stage::idle) { return index_result::fail({ errc::invalid_state, field::session }); }
    if (work == 0) {
      next_ = stage::idle;
      return index_result::fail({ errc::invalid_argument, field::work });
    }
    while (work-- != 0) {
      auto const result = advance(source);
      if (input_.error_) {
        next_ = stage::idle;
        return index_result::fail(*input_.error_);
      }
      if (!result.has_value() || *result.value_if() == index_status::done) {
        next_ = stage::idle;
        return result;
      }
      if (*result.value_if() == index_status::entry) { return result; }
    }
    return pending();
  }

  auto cancel() noexcept -> index_result
  {
    if (next_ == stage::idle) { return index_result::fail({ errc::invalid_state, field::session }); }
    next_ = stage::idle;
    return index_result::success(index_status::cancelled);
  }

  [[nodiscard]] auto current() const noexcept -> dacoexec::seven_zip::entry const & { return current_; }

  [[nodiscard]] auto progress() const noexcept -> unsigned { return file_; }
};

// NOLINTEND(cppcoreguidelines-avoid-magic-numbers,readability-magic-numbers)
}// namespace dacoexec::detail::seven_zip
#endif
