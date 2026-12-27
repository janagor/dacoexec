//! Seekable 7z listing and selected-file replay.
#ifndef DACOEXEC_SEVEN_ZIP_DECODER_HPP
#define DACOEXEC_SEVEN_ZIP_DECODER_HPP
#include <dacoexec/archive.hpp>// IWYU pragma: export
#include <dacoexec/detail/seven_zip/index.hpp>// IWYU pragma: export

namespace dacoexec::detail::seven_zip {
class reader
{
  codec::session state_{};
  payload body_;
  std::array<std::byte, name_capacity> name_{};
  archive::entry info_{};
  bool empty_{};
  bool integrity_{};

public:
  [[nodiscard]] static constexpr auto workspace_size(limits policy = {}) noexcept -> std::size_t
  { return valid(policy) ? workspace(policy.max_dictionary_bytes_) : 0; }

  auto reset(dacoexec::seven_zip::entry const &item, limits policy, storage memory) noexcept -> status
  {
    state_ = {};
    info_ = {};
    empty_ = true;
    auto const &info = item.info_;
    if (!valid(policy) || !info.size_ || info.kind_ != archive::kind::regular) {
      return status::fail({ errc::invalid_argument, field::limits });
    }
    auto const &sizes = item.sizes_;
    if (sizes.extent_ > policy.max_input_bytes_) { return status::fail({ errc::input_limit_exceeded, field::input }); }
    if (*info.size_ > policy.max_output_bytes_) { return status::fail({ errc::output_limit_exceeded, field::output }); }
    if (sizes.total_ > policy.max_total_bytes_ || sizes.files_ > policy.max_entries_
        || sizes.folders_ > policy.max_folders_ || sizes.header_ > policy.max_header_bytes_
        || sizes.expanded_ > policy.max_expanded_header_bytes_ || info.name_.size() > policy.max_name_bytes_) {
      return status::fail({ errc::capacity_exceeded, field::extra });
    }
    empty_ = item.parts_.empty();
    if (!empty_) {
      auto const &folder = item.folder_;
      if (folder.coders_ > policy.max_coders_ || folder.plain_ > policy.max_folder_bytes_
          || folder.dictionary() > policy.max_dictionary_bytes_) {
        return status::fail({ errc::capacity_exceeded, field::block_count });
      }
      auto const started = body_.start(sizes.extent_, folder, item.parts_, item.selected_, memory);
      if (!started.has_value()) { return started; }
    }
    integrity_ = item.folder_crc().has_value() || item.file_crc().has_value();
    std::ranges::copy(info.name_, name_.begin());
    info_ = info;
    info_.name_ = bytes(name_).first(info.name_.size());
    state_.reset();
    state_.progress_.reserved_bytes_ = *info.size_;
    return status::success();
  }

  auto step(archive::range_source auto &source, storage output, work_quota work) noexcept -> outcome
  {
    auto const started = state_.begin(0, false, work);
    if (auto const *bad = started.error_if()) { return outcome::fail(*bad); }
    codec::step_io pages{ .state_ = state_, .input_ = {}, .output_ = output };
    while (work-- != 0) {
      auto const advanced = empty_ ? outcome::success(step_status::done) : body_.advance(source, pages);
      if (!advanced.has_value()) { return state_.finish(advanced); }
      if (*advanced.value_if() == step_status::done) {
        info_.verified_ = integrity_;
        state_.progress_.frames_ = 1;
      }
      if (*advanced.value_if() != step_status::yielded) { return state_.finish(advanced); }
    }
    return more();
  }

  auto cancel() noexcept -> outcome { return state_.cancel(); }

  [[nodiscard]] auto metadata() const noexcept -> archive::entry const & { return info_; }

  [[nodiscard]] auto replayed_bytes() const noexcept -> std::uint64_t { return empty_ ? 0 : body_.replayed(); }

  // cppcheck-suppress returnByReference
  [[nodiscard]] auto progress() const noexcept -> decode_progress { return state_.progress_; }
};
}// namespace dacoexec::detail::seven_zip

namespace dacoexec::seven_zip {
inline constexpr unsigned decoder_revision = 1;
using index = detail::seven_zip::directory;
using decoder = detail::seven_zip::reader;
}// namespace dacoexec::seven_zip
#endif
