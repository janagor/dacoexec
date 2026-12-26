//! Forward-only TAR parser. Entry events pause before the first byte of a regular file.
#ifndef DACOEXEC_DETAIL_TAR_READER_HPP
#define DACOEXEC_DETAIL_TAR_READER_HPP
#include <dacoexec/detail/codec/step.hpp>
#include <dacoexec/detail/tar/pax.hpp>

namespace dacoexec::detail::tar {
inline auto more() noexcept -> outcome { return outcome::success(status::yielded); }

class reader
{
  enum class stage : std::uint8_t { header, body, pax, pad };
  stage stage_{};
  limits limits_{};
  std::optional<std::uint64_t> selected_;
  block header_{};
  std::size_t filled_{};
  std::size_t zero_blocks_{};
  std::uint64_t metadata_{};
  std::uint64_t remaining_{};
  std::size_t padding_{};
  bool deliver_{};
  bool local_pending_{};
  bool is_global_{};
  overrides global_;
  overrides local_;
  pax_record record_;
  std::array<char, limits{}.max_name_bytes_> name_{};
  std::size_t length_{};
  archive::entry info_{};

  auto reserve(std::uint64_t extra) noexcept -> result<void>
  {
    if (extra > limits_.max_metadata_bytes_ - metadata_) {
      return result<void>::fail({ errc::capacity_exceeded, field::extra });
    }
    metadata_ += extra;
    return result<void>::success();
  }

  auto set_name(overrides const &values, std::uint64_t base) noexcept -> result<void>
  {
    if (values.length_ != 0U) {
      length_ = values.length_;
      std::ranges::copy(std::span(values.name_).first(length_), name_.begin());
      return result<void>::success();
    }
    std::string_view const raw(header_.data(), header_.size());
    auto const string = [raw](std::size_t offset, std::size_t width) -> std::string_view {
      auto const part = raw.substr(offset, width);
      return part.substr(0, part.find('\0'));
    };
    auto const prefix = string(prefix_at, prefix_size);
    auto const name = string(0, mode);
    length_ = prefix.size() + static_cast<std::size_t>(!prefix.empty()) + name.size();
    if (length_ > limits_.max_name_bytes_) {
      return result<void>::fail({ errc::capacity_exceeded, field::name, base });
    }
    std::ranges::copy(prefix, name_.begin());
    if (!prefix.empty()) { name_.at(prefix.size()) = '/'; }
    std::ranges::copy(name, std::span(name_).subspan(length_ - name.size()).begin());
    return result<void>::success();
  }

  void end_body() noexcept
  {
    stage_ = (padding_ != 0U) ? stage::pad : stage::header;
    remaining_ = padding_;
  }

  auto begin_pax(header_info const &member, std::uint64_t base) noexcept -> outcome
  {

    is_global_ = member.type_ == 'g';
    if (member.size_ == 0) {
      return outcome::fail({ errc::invalid_archive, field::member_size, base + (size_at * support::bits_per_byte) });
    }
    if (is_global_ && local_pending_) { return outcome::fail({ errc::invalid_archive, field::extra, base }); }
    if (!is_global_ && !local_pending_) {
      local_ = global_;
      local_pending_ = true;
    }
    padding_ = padding(member.size_);
    auto const reserved = reserve(member.size_ + padding_);
    if (auto const *error = reserved.error_if()) { return outcome::fail(*error); }
    stage_ = stage::pax;
    remaining_ = member.size_;
    return more();
  }

  auto open(header_info const &member, decode_progress &progress, std::uint64_t base) noexcept -> outcome
  {
    if (member.type_ == 'g' || member.type_ == 'x') { return begin_pax(member, base); }
    if (progress.members_ >= limits_.max_entries_) {
      return outcome::fail({ errc::capacity_exceeded, field::member_count, base });
    }
    auto const &values = local_pending_ ? local_ : global_;
    local_pending_ = false;
    auto const named = set_name(values, base);
    if (auto const *error = named.error_if()) { return outcome::fail(*error); }
    auto const directory = member.type_ == '5';
    remaining_ = values.size_.value_or(member.size_);
    if (directory && (remaining_ != 0U)) {
      if (values.size_) { return outcome::fail({ errc::invalid_archive, field::member_size }); }
      return outcome::fail({ errc::invalid_archive, field::member_size, base + (size_at * support::bits_per_byte) });
    }
    if (remaining_ > limits_.max_entry_bytes_) {
      return outcome::fail({ errc::output_limit_exceeded, field::member_size });
    }
    padding_ = padding(remaining_);
    auto extent = progress.input_bytes_;
    for (auto const amount : { remaining_, static_cast<std::uint64_t>(padding_) }) {
      auto const added = codec::advance_count(extent, amount, field::payload_size);
      if (auto const *error = added.error_if()) { return outcome::fail(*error); }
    }
    if (extent > limits_.max_archive_bytes_) {
      return outcome::fail({ errc::input_limit_exceeded, field::payload_size });
    }
    auto const reserved = reserve(padding_);
    if (auto const *error = reserved.error_if()) { return outcome::fail(*error); }
    deliver_ = selected_ == progress.members_;
    if (deliver_) {
      if (directory) { return outcome::fail({ errc::invalid_argument, field::method }); }
      if (remaining_ > limits_.max_output_bytes_) {
        return outcome::fail({ errc::output_limit_exceeded, field::output });
      }
      progress.reserved_bytes_ = remaining_;
    }
    info_ = { .name_ = {},
      .index_ = progress.members_++,
      .size_ = remaining_,
      .compressed_size_ = std::nullopt,
      .modified_ = archive::timestamp{ .value_ = values.time_.value_or(member.time_),
        .format_ = archive::timestamp_format::unix_seconds },
      .kind_ = directory ? archive::kind::directory : archive::kind::regular };
    stage_ = (remaining_ != 0U) ? stage::body : stage::header;
    return outcome::success(status::entry);
  }

  auto header(codec::step_io &pages) noexcept -> outcome
  {
    if (filled_ == 0U) {
      auto const reserved = reserve(block_size);
      if (auto const *error = reserved.error_if()) { return outcome::fail(*error); }
    }
    auto const count = std::min(pages.input_.size(), block_size - filled_);
    auto const destination = std::as_writable_bytes(std::span(header_)).subspan(filled_, count);
    std::ranges::copy(pages.input_.first(count), destination.begin());
    auto const taken = pages.consume(count);
    if (auto const *error = taken.error_if()) { return outcome::fail(*error); }
    filled_ += count;
    if (filled_ != block_size) { return more(); }
    filled_ = 0;
    auto &progress = pages.state_.progress_;
    auto const base = progress.bit_offset_ - (block_size * 8);
    if (std::ranges::all_of(header_, [](char value) -> bool { return value == '\0'; })) {
      if (local_pending_) { return outcome::fail({ errc::invalid_archive, field::extra, base }); }
      if (zero_blocks_ < 2) { ++zero_blocks_; }
      return more();
    }
    if (zero_blocks_ != 0U) { return outcome::fail({ errc::invalid_archive, field::end_of_stream, base }); }
    auto const parsed = parse_header(header_, base);
    if (auto const *error = parsed.error_if()) { return outcome::fail(*error); }
    return open(*parsed.value_if(), progress, base);
  }

  auto finish(codec::session &state) const noexcept -> outcome
  {
    auto &progress = state.progress_;

    if (!state.final_) { return outcome::success(status::need_input); }
    if (zero_blocks_ < 2 || (filled_ != 0U)) {
      return outcome::fail({ errc::truncated_archive, field::end_of_stream, progress.bit_offset_ });
    }
    if (selected_ && *selected_ >= progress.members_) {
      return outcome::fail({ errc::invalid_argument, field::member_count });
    }
    progress.verified_bytes_ = progress.delivered_bytes_;
    return outcome::success(status::done);
  }

  auto consume_body(codec::step_io &pages, std::size_t count) noexcept -> outcome
  {
    auto const taken = pages.consume(count);
    if (auto const *error = taken.error_if()) { return outcome::fail(*error); }
    remaining_ -= count;
    if (remaining_ == 0U) {
      if (stage_ == stage::pad) {
        stage_ = stage::header;
      } else {
        end_body();
      }
    }
    return more();
  }

public:
  void reset(limits const &policy, std::optional<std::uint64_t> selected) noexcept
  {
    *this = reader{};
    limits_ = policy;
    selected_ = selected;
  }

  [[nodiscard]] auto current() const noexcept -> archive::entry
  {
    auto entry = info_;
    entry.name_ = std::as_bytes(std::span(name_).first(length_));
    return entry;
  }

  auto advance(codec::step_io &pages) noexcept -> outcome
  {
    auto &progress = pages.state_.progress_;
    if (pages.input_.empty()) { return finish(pages.state_); }
    if (stage_ == stage::header) { return header(pages); }
    std::size_t count =
      static_cast<unsigned>(std::min<std::uint64_t>({ remaining_, codec::step_slice, pages.input_.size() }));
    auto const bytes = pages.input_.first(count);
    if (stage_ == stage::body && deliver_) {
      if (pages.output_.empty()) { return outcome::success(status::need_output); }
      auto const sent = pages.drain(bytes);
      if (auto const *error = sent.error_if()) { return outcome::fail(*error); }
      count = *sent.value_if();
      progress.decoded_bytes_ += count;
    } else if (stage_ == stage::pax) {
      auto const examined = (record_.prefix_ != 0U) ? std::min(record_.length_ - record_.used_, count) : 1;
      auto const parsed = record_.read(bytes, remaining_, limits_, progress.bit_offset_, is_global_ ? global_ : local_);
      if (auto const *error = parsed.error_if()) {
        auto const taken = pages.consume(examined);
        if (!taken.has_value()) { return outcome::fail(*taken.error_if()); }
        return outcome::fail(*error);
      }
      count = *parsed.value_if();
    } else if (stage_ == stage::pad) {
      auto const bad = std::ranges::find_if(bytes, [](std::byte value) -> bool { return value != std::byte{}; });
      if (bad != bytes.end()) {
        auto const taken = pages.consume(static_cast<std::size_t>(bad - bytes.begin()));
        if (auto const *error = taken.error_if()) { return outcome::fail(*error); }
        return outcome::fail({ errc::invalid_archive, field::padding, progress.bit_offset_ });
      }
    }
    return consume_body(pages, count);
  }
};
}// namespace dacoexec::detail::tar
#endif
