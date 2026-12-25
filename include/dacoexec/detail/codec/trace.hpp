//! Per-call observation adapter. Neither the decoder nor its report stores a callback.
#ifndef DACOEXEC_CODEC_TRACE_HPP
#define DACOEXEC_CODEC_TRACE_HPP

#include <cstdint>
#include <dacoexec/decoder.hpp>
#include <dacoexec/detail/codec/count.hpp>
#include <dacoexec/detail/codec/step.hpp>
#include <dacoexec/result.hpp>
#include <dacoexec/trace.hpp>
#include <memory>
#include <span>

namespace dacoexec::detail::codec {
struct trace_io : step_io
{
  // Type-erase one synchronous callback so all collectors share one instrumented parser.
  using callback = auto (*)(void *, trace::event const &) noexcept -> trace::control;
  trace::summary &report_;// NOLINT(cppcoreguidelines-avoid-const-or-ref-data-members)
  void *object_;
  callback observe_;

  template<trace::observer Callback>
  trace_io(step_io pages, trace::summary &report, Callback &observer) noexcept
    : step_io(pages), report_(report), object_(std::addressof(observer)),
      observe_([](void *object, trace::event const &record) noexcept -> trace::control {
        return (*static_cast<Callback *>(object))(record);
      })
  {}

  [[nodiscard]] auto stopped() const noexcept -> bool { return report_.cancelled_ || report_.error_.has_value(); }

  void emit(std::uint64_t member,
    std::uint64_t block,
    trace::interval bits,
    trace::interval bytes,
    auto data) const noexcept
  {
    if (stopped()) { return; }
    auto const next = advance_count(report_.records_, 1, field::trace_sequence);
    if (auto const *error = next.error_if()) {
      report_.error_ = *error;
      return;
    }
    if (report_.suppressed_) {
      if (report_.omitted_ == 0) { report_.first_omitted_ = report_.records_; }
      // Omitted records are a subset of the checked sequence.
      ++report_.omitted_;
      return;
    }
    trace::event const record{
      .sequence_ = report_.records_, .member_ = member, .block_ = block, .bits_ = bits, .bytes_ = bytes, .data_ = data
    };
    auto const action = observe_(object_, record);
    report_.suppressed_ = action == trace::control::suppress;
    report_.cancelled_ = action == trace::control::cancel;
  }

  // The current member is the successor of the already verified members.
  void record(std::uint64_t block, trace::interval bits, trace::interval bytes, auto data) const noexcept
  {
    auto member = state_.progress_.members_;
    auto const next = advance_count(member, 1, field::member_count);
    if (auto const *error = next.error_if()) {
      report_.error_ = *error;
      return;
    }
    emit(member, block, bits, bytes, data);
  }

  void framing(trace::part part, std::uint64_t start, std::uint64_t value) const noexcept
  {
    auto const &progress = state_.progress_;
    record(0,
      { .begin_ = start, .end_ = progress.bit_offset_ },
      { .begin_ = progress.decoded_bytes_, .end_ = progress.decoded_bytes_ },
      trace::field_value{ .part_ = part, .value_ = value });
  }

  void check(trace::part part,
    trace::interval bits,
    trace::interval bytes,
    std::uint32_t expected,
    std::uint32_t actual) const noexcept
  { record(0, bits, bytes, trace::integrity{ .part_ = part, .expected_ = expected, .computed_ = actual }); }

  void open(trace::layer layer) const noexcept
  {
    auto const &progress = state_.progress_;
    record(0,
      { .begin_ = progress.bit_offset_, .end_ = progress.bit_offset_ },
      { .begin_ = progress.decoded_bytes_, .end_ = progress.decoded_bytes_ },
      trace::scope{ .layer_ = layer, .boundary_ = trace::boundary::begin });
  }

  void end_payload(std::uint64_t start) const noexcept
  {
    auto const &progress = state_.progress_;
    record(0,
      { .begin_ = start, .end_ = progress.bit_offset_ },
      { .begin_ = progress.verified_bytes_, .end_ = progress.decoded_bytes_ },
      trace::scope{ .layer_ = trace::layer::payload, .boundary_ = trace::boundary::end });
  }

  void block(trace::interval bits, trace::interval bytes, auto data) const noexcept
  { record(state_.progress_.blocks_, bits, bytes, data); }

  void block_field(trace::part part, std::uint64_t start, std::uint64_t value, unsigned index = 0) const noexcept
  {
    auto const &progress = state_.progress_;
    block({ .begin_ = start, .end_ = progress.bit_offset_ },
      { .begin_ = progress.decoded_bytes_, .end_ = progress.decoded_bytes_ },
      trace::field_value{ .part_ = part, .value_ = value, .index_ = index });
  }

  void install(trace::alphabet alphabet, std::span<unsigned const> widths = {}) const noexcept
  {
    auto const &progress = state_.progress_;
    block({ .begin_ = progress.bit_offset_, .end_ = progress.bit_offset_ },
      { .begin_ = progress.decoded_bytes_, .end_ = progress.decoded_bytes_ },
      trace::table{ .alphabet_ = alphabet, .fixed_ = widths.empty(), .widths_ = widths });
  }

  [[nodiscard]] auto finish(step_result status) const noexcept -> step_result
  {
    if (!stopped() && (!status.has_value() || *status.value_if() == step_status::done)) {
      auto const &progress = state_.progress_;
      trace::end terminal{};
      if (auto const *error = status.error_if()) { terminal.error_ = *error; }
      emit(0,
        0,
        { .begin_ = 0, .end_ = progress.bit_offset_ },
        { .begin_ = 0, .end_ = progress.decoded_bytes_ },
        terminal);
    }
    if (report_.error_) { return step_result::fail(*report_.error_); }
    // A callback can cancel on the very transition that diagnoses bad
    // input. Preserve that diagnostic independently of its control outcome.
    if (auto const *error = status.error_if()) { report_.error_ = *error; }
    return report_.cancelled_ ? step_result::success(step_status::cancelled) : status;
  }
};
template<class Pages>
concept observed = requires(Pages &pages) { pages.report_; };
}// namespace dacoexec::detail::codec
#endif
