//! GIF codes may straddle sub-block length bytes. The first actual bit owns each diagnostic.
#ifndef DACOEXEC_DETAIL_GIF_CODES_HPP
#define DACOEXEC_DETAIL_GIF_CODES_HPP
#include <dacoexec/detail/gif/canvas.hpp>
#include <dacoexec/detail/lzw/input_dictionary.hpp>

namespace dacoexec::detail::gif {
class codes
{
  lzw::input_dictionary dictionary_;
  std::array<std::byte, lzw::code_count> phrase_{};
  unsigned clear_{};
  unsigned initial_{};
  unsigned width_{};
  unsigned code_{};
  unsigned filled_{};
  unsigned bits_{};
  unsigned pending_{};
  std::uint64_t position_{};

  void clear() noexcept
  {
    width_ = initial_;
    dictionary_.reset(clear_, 2);
  }

public:
  auto start(std::byte value, std::uint64_t position) noexcept -> result<void>
  {
    auto const minimum = std::to_integer<unsigned>(value);
    if (minimum < 2 || minimum > octet) {
      return result<void>::fail({ errc::invalid_payload, field::code_length, position });
    }
    clear_ = 1U << minimum;
    initial_ = minimum + 1;
    clear();
    code_ = filled_ = bits_ = pending_ = 0;
    return result<void>::success();
  }

  [[nodiscard]] auto empty() const noexcept -> bool { return pending_ == 0; }

  void supply(unsigned value) noexcept
  {
    bits_ = value;
    pending_ = octet;
  }

  auto advance(canvas &target, palette const &colors, frame_info const &frame, std::uint64_t cursor) noexcept
    -> result<bool>
  {
    using ended = result<bool>;
    if (filled_ == 0) { position_ = cursor - pending_; }
    auto const count = std::min(pending_, width_ - filled_);
    code_ |= (bits_ & ((1U << count) - 1U)) << filled_;
    bits_ >>= count;
    pending_ -= count;
    filled_ += count;
    if (filled_ < width_) { return ended::success(false); }
    auto const value = code_;
    code_ = filled_ = 0;
    if (value == clear_) {
      clear();
      return ended::success(false);
    }
    if (value == clear_ + 1) {
      if (!target.complete()) { return ended::fail({ errc::invalid_payload, field::plain_size, position_ }); }
      return ended::success(true);
    }
    std::size_t produced{};
    auto const expanded = dictionary_.expand(value, phrase_, produced, position_);
    if (auto const *error = expanded.error_if()) { return ended::fail(*error); }
    grow(width_, dictionary_.next());
    auto const drawn = target.draw(bytes(phrase_).first(produced), colors, frame, position_);
    if (auto const *error = drawn.error_if()) { return ended::fail(*error); }
    return ended::success(false);
  }
};
}// namespace dacoexec::detail::gif
#endif
