//! Constant-storage observer for the bounded stream schedule fuzzers.
#ifndef DACOEXEC_TEST_TRACE_AUDIT_HPP
#define DACOEXEC_TEST_TRACE_AUDIT_HPP

#include <algorithm>
#include <cstdint>
#include <dacoexec/decoder.hpp>
#include <dacoexec/trace.hpp>
#include <variant>

namespace dacoexec::test {
struct trace_audit
{
  std::uint64_t bits_;
  std::uint64_t limit_;
  std::uint64_t suppress_ = 0;
  std::uint64_t calls_ = 0;
  std::uint64_t cursor_ = 0;
  std::uint64_t decoded_ = 0;
  std::uint64_t member_start_ = 0;
  std::uint64_t blocks_ = 0;
  std::uint64_t members_ = 0;
  bool ended_ = false;
  bool valid_ = true;

  static auto inside(trace::interval span, std::uint64_t maximum) noexcept -> bool
  { return span.begin_ <= span.end_ && span.end_ <= maximum; }

  auto token(trace::event const &record, trace::token const &data) const noexcept -> bool
  {
    auto const bits = record.bits_;
    auto const bytes = record.bytes_;
    if (bytes.begin_ != decoded_ || bytes.end_ - bytes.begin_ != data.length_) { return false; }
    constexpr auto octet = 8;
    if (data.operation_ == trace::operation::stored) { return bits.end_ - bits.begin_ == data.length_ * octet; }
    auto const &code = data.literal_length_;
    if (code.bits_.begin_ != bits.begin_ || code.bits_.end_ != code.extra_.begin_ || !inside(code.bits_, bits.end_)
        || !inside(code.extra_, bits.end_)) {
      return false;
    }
    if (data.operation_ == trace::operation::literal) { return code.bits_.end_ == bits.end_ && data.length_ == 1; }
    auto const &distance = data.distance_code_;
    return distance.bits_.begin_ == code.extra_.end_ && distance.bits_.end_ == distance.extra_.begin_
           && distance.extra_.end_ == bits.end_ && inside(distance.bits_, bits.end_) && data.distance_ > 0
           && data.source_.begin_ >= member_start_ && data.source_.begin_ + data.distance_ == bytes.begin_
           && data.source_.end_ + data.distance_ == bytes.end_;
  }

  auto accept(trace::event const &event) noexcept -> bool
  {
    if (ended_ || event.sequence_ != calls_ || !inside(event.bits_, bits_) || !inside(event.bytes_, limit_)) {
      return false;
    }
    if (auto const *scope = std::get_if<trace::scope>(&event.data_)) {
      if (scope->boundary_ == trace::boundary::begin) {
        if (scope->layer_ == trace::layer::block && event.block_ != ++blocks_) { return false; }
        if (scope->layer_ == trace::layer::member) {
          if (event.member_ != ++members_) { return false; }
          member_start_ = decoded_;
        }
      }
      return event.bits_.end_ == cursor_ && event.bytes_.end_ == decoded_;
    }
    if (auto const *end = std::get_if<trace::end>(&event.data_)) {
      ended_ = true;
      return end->error_.has_value() || (event.bits_.end_ == cursor_ && event.bytes_.end_ == decoded_);
    }
    if (event.block_ != 0 && event.block_ != blocks_) { return false; }
    if (auto const *table = std::get_if<trace::table>(&event.data_)) {
      constexpr unsigned max_width = 15;
      constexpr unsigned max_size = 286;
      return table->widths_.size() <= max_size && table->fixed_ == table->widths_.empty()
             && std::ranges::all_of(
               table->widths_, [=](unsigned width) noexcept -> bool { return width <= max_width; });
    }
    if (std::holds_alternative<trace::integrity>(event.data_)) {
      return event.bytes_.begin_ >= member_start_ && event.bytes_.end_ <= decoded_;
    }
    if (event.bits_.begin_ != cursor_) { return false; }
    cursor_ = event.bits_.end_;
    if (auto const *data = std::get_if<trace::token>(&event.data_)) {
      if (!token(event, *data)) { return false; }
      decoded_ = event.bytes_.end_;
    } else if (event.bytes_.begin_ != decoded_ || event.bytes_.end_ != decoded_) {
      return false;
    }
    return true;
  }

  auto operator()(trace::event const &event) noexcept -> trace::control
  {
    ++calls_;
    valid_ = valid_ && accept(event);
    return calls_ == suppress_ ? trace::control::suppress : trace::control::proceed;
  }

  [[nodiscard]] auto matches(trace::summary const &report, decode_progress const &progress) const noexcept -> bool
  {
    if (!valid_ || report.cancelled_ || report.omitted_ + calls_ != report.records_) { return false; }
    if (report.omitted_ != 0) { return calls_ == suppress_ && report.first_omitted_ == calls_ + 1 && !ended_; }
    return ended_ && report.first_omitted_ == 0
           && (!progress.complete_
               || (cursor_ == progress.bit_offset_ && decoded_ == progress.decoded_bytes_ && blocks_ == progress.blocks_
                   && members_ == progress.members_));
  }
};
}// namespace dacoexec::test
#endif
