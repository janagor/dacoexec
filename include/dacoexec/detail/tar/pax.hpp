//! Incremental POSIX extended header records. Values are copied before releasing an input page.
#ifndef DACOEXEC_DETAIL_TAR_PAX_HPP
#define DACOEXEC_DETAIL_TAR_PAX_HPP
#include <charconv>
#include <dacoexec/detail/tar/wire.hpp>
#include <system_error>

namespace dacoexec::detail::tar {
struct overrides
{
  std::array<char, limits{}.max_name_bytes_> name_{};
  std::size_t length_{};
  std::optional<std::uint64_t> size_;
  std::optional<std::uint64_t> time_;

  auto set_number(bool timestamp, std::string_view value, std::uint64_t base) noexcept -> result<void>
  {
    auto &number = timestamp ? time_ : size_;
    if (value.empty()) {
      number.reset();
      return result<void>::success();
    }
    if (timestamp) {
      if (value.front() == '-') { return result<void>::fail({ errc::unsupported_coder, field::timestamp, base }); }
      auto const point = value.find('.');
      if (point != value.npos) {
        auto const fraction = value.substr(point + 1);
        if (fraction.empty() || fraction.find_first_not_of("0123456789") != fraction.npos) {
          return result<void>::fail({ errc::invalid_archive, field::timestamp, base });
        }
        value = value.substr(0, point);
      }
    }
    std::uint64_t parsed{};
    auto const *const last = std::to_address(value.end());
    auto const [end, code] = std::from_chars(std::to_address(value.begin()), last, parsed);
    if (code != std::errc{} || end != last) {
      return result<void>::fail(
        { code == std::errc::result_out_of_range ? errc::numeric_overflow : errc::invalid_archive,
          field::integer,
          base });
    }
    number = parsed;
    return result<void>::success();
  }

  auto assign(std::string_view key, std::string_view value, limits const &policy, std::uint64_t base) noexcept
    -> result<void>
  {
    if (key == "path") {
      if (value.find('\0') != value.npos) { return result<void>::fail({ errc::invalid_archive, field::name, base }); }
      if (value.size() > std::min(policy.max_name_bytes_, name_.size())) {
        return result<void>::fail({ errc::capacity_exceeded, field::name, base });
      }
      length_ = value.size();
      std::ranges::copy(value, name_.begin());
    } else if (key == "size" || key == "mtime") {
      return set_number(key == "mtime", value, base);
    } else if (key.starts_with("GNU.sparse") || key == "SCHILY.realsize"
               || (key == "SCHILY.filetype" && value == "sparse")) {
      return result<void>::fail({ errc::unsupported_coder, field::method, base });
    }
    return result<void>::success();
  }
};

struct pax_record
{
  static constexpr unsigned decimal_base = 10;
  std::array<char, limits{}.max_pax_record_bytes_> bytes_{};
  std::size_t used_{};
  std::size_t length_{};
  std::size_t prefix_{};

  auto read(std::span<std::byte const> bytes,
    std::uint64_t left,
    limits const &policy,
    std::uint64_t cursor,
    overrides &target) noexcept -> result<std::size_t>
  {
    using count = result<std::size_t>;
    auto const start = cursor - (used_ * 8);
    auto const invalid = count::fail({ errc::invalid_archive, field::extra, start });
    auto const capacity = std::min(policy.max_pax_record_bytes_, bytes_.size());
    if (prefix_ == 0) {
      auto const digit = std::to_integer<unsigned>(bytes.front());
      ++used_;
      if (digit >= '0' && digit <= '9') {
        length_ = (length_ * decimal_base) + digit - '0';
      } else if (digit == ' ' && length_ >= used_ + 3 && length_ - used_ <= left - 1) {
        prefix_ = used_;
      } else {
        return invalid;
      }
      if (used_ > capacity || length_ > capacity) {
        return count::fail({ errc::capacity_exceeded, field::extra, start });
      }
      if (left == 1) { return invalid; }
      return count::success(1);
    }
    auto const length = std::min(bytes.size(), length_ - used_);
    auto destination = std::as_writable_bytes(std::span(bytes_)).subspan(used_, length);
    std::ranges::copy(bytes.first(length), destination.begin());
    used_ += length;
    if (used_ == length_) {
      auto const body = std::string_view(bytes_.data(), length_).substr(prefix_, length_ - prefix_ - 1);
      auto const split = body.find('=');
      auto const key = body.substr(0, split);
      // Unknown extensions may carry binary values. Only the key and
      // the fields interpreted by this reader have textual syntax.
      if (bytes_.at(length_ - 1) != '\n' || key.empty() || split == body.npos || key.find('\0') != key.npos
          || key.find('\n') != key.npos) {
        return invalid;
      }
      auto const action = target.assign(key, body.substr(split + 1), policy, start);
      if (auto const *error = action.error_if()) { return count::fail(*error); }
      prefix_ = 0;
      used_ = 0;
      length_ = 0;
    }
    return count::success(length);
  }
};
}// namespace dacoexec::detail::tar
#endif
