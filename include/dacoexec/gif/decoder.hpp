//! Strict forward GIF87a/GIF89a reader. Each frame event follows a complete composited RGBA canvas.
#ifndef DACOEXEC_GIF_DECODER_HPP
#define DACOEXEC_GIF_DECODER_HPP
#include <dacoexec/detail/gif/codes.hpp>
#include <dacoexec/detail/gif/wire.hpp>// IWYU pragma: export
#include <dacoexec/image.hpp>// IWYU pragma: export

namespace dacoexec::gif {
[[nodiscard]] inline auto inspect(std::span<std::byte const> input, limits const &policy = {}) noexcept -> result<info>
{
  namespace wire = detail::gif;
  using checked = result<info>;
  if (wire::logical_size > policy.max_input_bytes_) {
    return checked::fail({ errc::input_limit_exceeded, field::input });
  }
  if (wire::logical_size > policy.max_metadata_bytes_) {
    return checked::fail({ errc::capacity_exceeded, field::extra });
  }
  if (policy.max_frames_ == 0) { return checked::fail({ errc::capacity_exceeded, field::frame_count }); }
  if (input.size() < wire::logical_size) {
    return checked::fail({ errc::truncated_input, field::input, input.size() * wire::octet });
  }
  auto const signature = input.first(wire::signature_size);
  if (!std::ranges::equal(signature, std::as_bytes(std::span(wire::version87)))
      && !std::ranges::equal(signature, std::as_bytes(std::span(wire::version89)))) {
    return checked::fail({ errc::invalid_archive, field::signature, 0 });
  }
  info value{};
  value.width_ = wire::u16(input, wire::screen_at::width);
  value.height_ = wire::u16(input, wire::screen_at::height);
  value.palette_size_ = wire::palette_size(wire::u8(input, wire::screen_at::flags));
  value.background_ = wire::u8(input, wire::screen_at::background);
  value.aspect_ = wire::u8(input, wire::screen_at::aspect);
  if (value.width_ == 0 || value.height_ == 0) {
    auto const offset = value.width_ == 0 ? wire::screen_at::width : wire::screen_at::height;
    return checked::fail({ errc::invalid_archive, field::plain_size, offset * wire::octet });
  }
  if (value.palette_size_ != 0 && value.background_ >= value.palette_size_) {
    return checked::fail({ errc::invalid_archive, field::dictionary, (wire::logical_size - 2) * wire::octet });
  }
  auto const measured = wire::canvas_size(value.width_, value.height_, policy);
  if (auto const *error = measured.error_if()) { return checked::fail(*error); }
  value.canvas_bytes_ = *measured.value_if();
  if (value.canvas_bytes_ > policy.max_output_bytes_) {
    return checked::fail({ errc::output_limit_exceeded, field::output });
  }
  return checked::success(value);
}
}// namespace dacoexec::gif

namespace dacoexec::detail::gif {
class decoder
{
  enum class stage : std::uint8_t {
    header,
    global_palette,
    tag,
    label,
    control,
    application,
    block_length,
    block,
    rectangle,
    local_palette,
    minimum,
    initialize,
    backup,
    length,
    data,
    terminator,
    drain,
    dispose,
    eof
  };
  codec::session state_{};
  limits policy_{};
  info info_{};
  frame_info frame_{};
  canvas canvas_;
  codes codes_;
  palette global_{};
  palette local_{};
  std::array<std::byte, max_byte> fixed_{};
  stage stage_ = stage::header;
  std::size_t needed_{};
  std::size_t have_{};
  std::uint64_t metadata_{};
  std::size_t color_{};
  std::size_t left_{};
  std::size_t sent_{};
  std::uint64_t transparency_position_{};
  bool control_{};
  bool looping_{};

  static auto more() noexcept -> outcome { return outcome::success(status::yielded); }

  auto expect(stage next, std::size_t count = 1) noexcept -> outcome
  {
    stage_ = next;
    needed_ = count;
    have_ = 0;
    return more();
  }

  [[nodiscard]] auto start() const noexcept -> std::uint64_t
  { return state_.progress_.bit_offset_ - (needed_ * octet); }

  [[nodiscard]] auto invalid(field item, std::size_t offset = 0) const noexcept -> outcome
  { return outcome::fail({ errc::invalid_archive, item, start() + (offset * octet) }); }

  [[nodiscard]] auto missing() const noexcept -> outcome
  {
    if (!state_.final_) { return outcome::success(status::need_input); }
    return outcome::fail({ errc::truncated_input, field::input, state_.progress_.bit_offset_ });
  }

  auto header() noexcept -> outcome
  {
    auto const parsed = dacoexec::gif::inspect(fixed_, policy_);
    if (auto const *error = parsed.error_if()) { return outcome::fail(*error); }
    info_ = *parsed.value_if();
    auto const ready = canvas_.start(info_);
    if (auto const *error = ready.error_if()) { return outcome::fail(*error); }
    color_ = 0;
    if (info_.palette_size_ == 0) { return expect(stage::tag); }
    return expect(stage::global_palette, 3);
  }

  auto read_color(bool local) noexcept -> outcome
  {
    auto &table = local ? local_ : global_;
    table.at(color_++) = { fixed_.at(0), fixed_.at(1), fixed_.at(2), std::byte{ max_byte } };
    if (color_ < (local ? frame_.palette_size_ : info_.palette_size_)) { return expect(stage_, 3); }
    return expect(local ? stage::minimum : stage::tag);
  }

  auto tag() noexcept -> outcome
  {
    switch (u8(fixed_)) {
    case trailer:
      if (state_.progress_.frames_ == 0 || control_) { return invalid(field::end_of_stream); }
      return expect(stage::eof);
    case extension:
      return expect(stage::label);
    case descriptor:
      return expect(stage::rectangle, rectangle_size);
    default:
      return invalid(field::frame_tag);
    }
  }

  auto label() noexcept -> outcome
  {
    looping_ = false;
    switch (u8(fixed_)) {
    case control_label:
      if (control_) { return invalid(field::flags); }
      return expect(stage::control, control_size);
    case application_label:
      return expect(stage::application, netscape.size() + 1);
    case plain_text:
      return outcome::fail({ errc::unsupported_coder, field::method, start() });
    default:
      return expect(stage::block_length);
    }
  }

  auto graphics() noexcept -> outcome
  {
    if (u8(fixed_) != 4) { return invalid(field::payload_size); }
    if (u8(fixed_, control_size - 1) != 0) { return invalid(field::end_of_stream, control_size - 1); }
    auto const flags = u8(fixed_, 1);
    if ((flags & control_reserved) != 0) { return invalid(field::flags, 1); }
    if ((flags & 2U) != 0) { return outcome::fail({ errc::unsupported_coder, field::flags, start() + octet }); }
    control_ = true;
    frame_.control_.delay_cs_ = u16(fixed_, 2);
    frame_.control_.disposal_ = static_cast<disposal>(flags >> 2U);
    if ((flags & 1U) != 0) {
      frame_.control_.transparent_ = u8(fixed_, 4);
      transparency_position_ = start() + (4ULL * octet);
    }
    return expect(stage::tag);
  }

  auto app() noexcept -> outcome
  {
    if (u8(fixed_) != netscape.size()) { return invalid(field::payload_size); }
    auto const name = bytes(fixed_).subspan(1, netscape.size());
    looping_ = std::ranges::equal(name, std::as_bytes(std::span(netscape)))
               || std::ranges::equal(name, std::as_bytes(std::span(animexts)));
    if (looping_ && info_.repeats_) { return invalid(field::extra); }
    return expect(stage::block_length);
  }

  auto block_length() noexcept -> outcome
  {
    auto const count = u8(fixed_);
    if (looping_ && (info_.repeats_ ? count != 0 : count != 3)) { return invalid(field::extra); }
    if (count == 0) { return expect(stage::tag); }
    return expect(stage::block, count);
  }

  auto block() noexcept -> outcome
  {
    if (looping_) {
      if (u8(fixed_) != 1) { return invalid(field::extra); }
      info_.repeats_ = u16(fixed_, 1);
    }
    return expect(stage::block_length);
  }

  auto rectangle() noexcept -> outcome
  {
    auto &progress = state_.progress_;
    if (progress.frames_ >= policy_.max_frames_) {
      return outcome::fail({ errc::capacity_exceeded, field::frame_count });
    }
    frame_.left_ = u16(fixed_, rectangle_at::left);
    frame_.top_ = u16(fixed_, rectangle_at::top);
    frame_.width_ = u16(fixed_, rectangle_at::width);
    frame_.height_ = u16(fixed_, rectangle_at::height);
    if (auto const offset = invalid_rectangle_field(info_, frame_)) { return invalid(field::plain_size, *offset); }
    auto const flags = u8(fixed_, rectangle_at::flags);
    if ((flags & image_reserved) != 0) { return invalid(field::flags, rectangle_at::flags); }
    frame_.local_ = (flags & palette_flag) != 0;
    frame_.interlaced_ = (flags & interlace_flag) != 0;
    frame_.palette_size_ = frame_.local_ ? palette_size(flags) : info_.palette_size_;
    if (frame_.control_.transparent_ >= frame_.palette_size_) {
      return outcome::fail({ errc::invalid_archive, field::dictionary, transparency_position_ });
    }
    if (frame_.palette_size_ == 0) { return invalid(field::dictionary, rectangle_at::flags); }
    auto const reserved = codec::advance_count(progress.reserved_bytes_, info_.canvas_bytes_, field::output);
    if (auto const *error = reserved.error_if()) { return outcome::fail(*error); }
    if (progress.reserved_bytes_ > policy_.max_output_bytes_) {
      progress.reserved_bytes_ -= info_.canvas_bytes_;
      return outcome::fail({ errc::output_limit_exceeded, field::output });
    }
    color_ = 0;
    if (frame_.local_) { return expect(stage::local_palette, 3); }
    return expect(stage::minimum);
  }

  auto begin() noexcept -> outcome
  {
    auto const started = codes_.start(fixed_.front(), start());
    if (auto const *error = started.error_if()) { return outcome::fail(*error); }
    auto const background = info_.palette_size_ != 0 ? global_.at(info_.background_) : color{};
    auto const ready = canvas_.begin(frame_, background, policy_.max_workspace_bytes_);
    if (auto const *error = ready.error_if()) { return outcome::fail(*error); }
    if (state_.progress_.frames_ == 0) { return expect(stage::initialize); }
    return backup();
  }

  auto backup() noexcept -> outcome
  { return expect(frame_.control_.disposal_ == disposal::previous ? stage::backup : stage::length); }

  auto ready() noexcept -> outcome
  {
    if (u8(fixed_) != 0) { return invalid(field::end_of_stream); }
    state_.progress_.decoded_bytes_ = state_.progress_.reserved_bytes_;
    sent_ = 0;
    return expect(stage::drain);
  }

  auto parse() noexcept -> outcome
  {
    switch (stage_) {
    case stage::header:
      return header();
    case stage::global_palette:
      return read_color(false);
    case stage::local_palette:
      return read_color(true);
    case stage::tag:
      return tag();
    case stage::label:
      return label();
    case stage::control:
      return graphics();
    case stage::application:
      return app();
    case stage::block_length:
      return block_length();
    case stage::block:
      return block();
    case stage::rectangle:
      return rectangle();
    case stage::minimum:
      return begin();
    case stage::length:
      left_ = u8(fixed_);
      if (left_ == 0) { return invalid(field::end_of_stream); }
      return expect(stage::data);
    case stage::terminator:
      return ready();
    default:
      return outcome::fail({ errc::invalid_state, field::session });
    }
  }

  auto fixed(codec::step_io &pages) noexcept -> outcome
  {
    if (pages.input_.empty()) { return missing(); }
    if (have_ == 0) {
      if (needed_ > policy_.max_metadata_bytes_ - metadata_) {
        return outcome::fail({ errc::capacity_exceeded, field::extra });
      }
      metadata_ += needed_;
    }
    auto const remaining = policy_.max_input_bytes_ - state_.progress_.input_bytes_;
    if (remaining == 0) { return outcome::fail({ errc::input_limit_exceeded, field::input }); }
    auto const count =
      static_cast<unsigned>(std::min<std::uint64_t>({ needed_ - have_, pages.input_.size(), remaining }));
    std::ranges::copy(pages.input_.first(count), std::span(fixed_).subspan(have_).begin());
    auto const taken = pages.consume(count);
    if (auto const *error = taken.error_if()) { return outcome::fail(*error); }
    have_ += count;
    return have_ == needed_ ? parse() : more();
  }

  auto data(codec::step_io &pages) noexcept -> outcome
  {
    if (codes_.empty()) {
      if (left_ == 0) { return expect(stage::length); }
      if (pages.input_.empty()) { return missing(); }
      if (state_.progress_.input_bytes_ == policy_.max_input_bytes_) {
        return outcome::fail({ errc::input_limit_exceeded, field::input });
      }
      codes_.supply(u8(pages.input_));
      auto const taken = pages.consume(1);
      if (auto const *error = taken.error_if()) { return outcome::fail(*error); }
      --left_;
    }
    auto const next = codes_.advance(canvas_, frame_.local_ ? local_ : global_, frame_, state_.progress_.bit_offset_);
    if (auto const *error = next.error_if()) { return outcome::fail(*error); }
    if (!*next.value_if()) { return more(); }
    if (left_ != 0) {
      return outcome::fail({ errc::invalid_payload, field::end_of_stream, state_.progress_.bit_offset_ });
    }
    return expect(stage::terminator);
  }

  auto drain(codec::step_io &pages) noexcept -> outcome
  {
    if (pages.output_.empty()) { return outcome::success(status::need_output); }
    auto const sent = pages.drain(canvas_.pixels().subspan(sent_));
    if (auto const *error = sent.error_if()) { return outcome::fail(*error); }
    sent_ += *sent.value_if();
    if (sent_ < info_.canvas_bytes_) { return more(); }
    ++state_.progress_.frames_;
    stage_ = stage::dispose;
    return outcome::success(status::frame);
  }

  auto dispose() noexcept -> outcome
  {
    if (frame_.control_.disposal_ >= disposal::background && !canvas_.transform(operation::dispose, frame_)) {
      return more();
    }
    frame_ = {};
    control_ = false;
    return expect(stage::tag);
  }

  auto advance(codec::step_io &pages) noexcept -> outcome
  {
    switch (stage_) {
    case stage::initialize:
      return canvas_.transform(operation::initialize, frame_) ? backup() : more();
    case stage::backup:
      return canvas_.transform(operation::backup, frame_) ? expect(stage::length) : more();
    case stage::data:
      return data(pages);
    case stage::drain:
      return drain(pages);
    case stage::dispose:
      return dispose();
    case stage::eof:
      if (!pages.input_.empty()) {
        return outcome::fail({ errc::invalid_archive, field::end_of_stream, state_.progress_.bit_offset_ });
      }
      if (!state_.final_) { return outcome::success(status::need_input); }
      state_.progress_.verified_bytes_ = state_.progress_.delivered_bytes_;
      return outcome::success(status::done);
    default:
      return fixed(pages);
    }
  }

public:
  auto reset(limits policy, std::span<std::byte> canvas, std::span<std::byte> previous = {}) noexcept -> result<void>
  {
    state_.reset();
    policy_ = policy;
    canvas_.reset(canvas, previous);
    frame_ = {};
    info_ = {};
    metadata_ = 0;
    control_ = false;
    looping_ = false;
    static_cast<void>(expect(stage::header, logical_size));
    return result<void>::success();
  }

  auto step(bytes input, bool final, std::span<std::byte> output, work_quota work) noexcept -> outcome
  {
    auto const started = state_.begin(input.size(), final, work);
    if (auto const *error = started.error_if()) { return outcome::fail(*error); }
    codec::step_io pages{ .state_ = state_, .input_ = input, .output_ = output };
    while (work-- != 0) {
      auto const next = advance(pages);
      if (auto const *error = next.error_if()) {
        state_.active_ = false;
        return outcome::fail(*error);
      }
      if (*next.value_if() == status::done) {
        state_.progress_.complete_ = true;
        state_.active_ = false;
      }
      if (*next.value_if() != status::yielded) { return next; }
    }
    return more();
  }

  auto cancel() noexcept -> outcome
  {
    auto const stopped = state_.cancel();
    if (auto const *error = stopped.error_if()) { return outcome::fail(*error); }
    return outcome::success(status::cancelled);
  }

  [[nodiscard]] auto progress() const noexcept -> decode_progress { return state_.progress_; }

  [[nodiscard]] auto screen() const noexcept -> info { return info_; }

  [[nodiscard]] auto current() const noexcept -> frame_info { return frame_; }
};
}// namespace dacoexec::detail::gif

namespace dacoexec::gif {
inline constexpr unsigned decoder_revision = 1;
inline constexpr std::size_t header_bytes = detail::gif::logical_size;
using decoder = detail::gif::decoder;
}// namespace dacoexec::gif
#endif
