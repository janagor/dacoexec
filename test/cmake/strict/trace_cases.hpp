//! Installed, exception-disabled, bounded caller for the observed decoder surface.
#ifndef DACOEXEC_TEST_TRACE_CASES_HPP
#define DACOEXEC_TEST_TRACE_CASES_HPP

#include <algorithm>
#include <array>
#include <concepts>
#include <cstddef>
#include <cstdint>
#include <dacoexec/decoder.hpp>
#include <dacoexec/deflate_decoder.hpp>
#include <dacoexec/gzip_decoder.hpp>
#include <dacoexec/result.hpp>
#include <dacoexec/rle_decoder.hpp>
#include <dacoexec/trace.hpp>
#include <dacoexec/zlib_decoder.hpp>
#include <span>
#include <variant>

namespace dacoexec::test {
namespace observation {
  struct collector
  {
    std::uint64_t calls_ = 0;
    std::uint64_t stop_ = 0;
    trace::control action_ = trace::control::proceed;
    trace::event last_{};

    auto operator()(trace::event const &record) noexcept -> trace::control
    {
      // Drop borrowed table spans immediately.
      if (!std::holds_alternative<trace::table>(record.data_)) { last_ = record; }
      ++calls_;
      return calls_ == stop_ ? action_ : trace::control::proceed;
    }
  };

  template<class Decoder>
  concept observable = requires(Decoder &decoder, collector &log) {
    { decoder.step({}, true, {}, 1, log) } noexcept -> std::same_as<result<step_status>>;
    { decoder.observation() } noexcept -> std::same_as<trace::summary>;
  };

  static_assert(trace::revision == 1);
  static_assert(observable<deflate::decoder> && observable<zlib::decoder> && observable<gzip::decoder>);
  static_assert(!observable<rle::decoder>);

  template<observable Decoder>
  auto compare(std::span<std::byte const> input, bool valid, bool suppress) noexcept -> std::uint64_t
  {
    Decoder ordinary;
    Decoder traced;
    if (!ordinary.reset().has_value() || !traced.reset().has_value()) { return 0; }
    collector log{};
    if (suppress) {
      log.stop_ = 1;
      log.action_ = trace::control::suppress;
    }
    constexpr unsigned bound = 1024;
    for (unsigned call = 0; call < bound; ++call) {
      auto const page = input.first(std::min<std::size_t>(1, input.size()));
      bool const final = page.size() == input.size();
      std::array<std::byte, 1> actual{};
      std::array<std::byte, 1> expected{};
      auto const size = call % 2;
      auto const baseline = ordinary.step(page, final, std::span(expected).first(size), 1);
      auto const observed = traced.step(page, final, std::span(actual).first(size), 1, log);
      auto const progress = traced.progress();
      if (ordinary.progress() != progress || actual != expected || baseline.has_value() != observed.has_value()) {
        return 0;
      }
      input = input.subspan(progress.consumed_);
      auto const report = traced.observation();
      if (report.records_ - report.omitted_ != log.calls_ || report.cancelled_) { return 0; }
      if (observed.has_value()) {
        if (*baseline.value_if() != *observed.value_if()) { return 0; }
        if (*observed.value_if() != step_status::done) { continue; }
      } else if (*observed.error_if() != *baseline.error_if() || report.error_ != *baseline.error_if()) {
        return 0;
      }
      if (progress.complete_ != valid || valid != observed.has_value()) { return 0; }
      if (suppress) {
        if (log.calls_ != 1 || report.first_omitted_ != 2) { return 0; }
      } else {
        auto const *end = std::get_if<trace::end>(&log.last_.data_);
        if (end == nullptr || end->error_ != report.error_ || report.omitted_ != 0) { return 0; }
      }
      return report.records_;
    }
    return 0;
  }

  template<observable Decoder> auto exercise(std::span<unsigned char const> wire) noexcept -> bool
  {
    auto const input = std::as_bytes(wire);
    auto const short_input = input.first(input.size() - 1);
    auto const count = compare<Decoder>(input, true, false);
    auto const truncated = compare<Decoder>(short_input, false, false);
    if (count == 0 || truncated == 0 || count != compare<Decoder>(input, true, true)
        || truncated != compare<Decoder>(short_input, false, true)) {
      return false;
    }

    Decoder decoder;
    std::array<std::byte, 4> output{};
    constexpr work_quota work = 512;
    for (std::uint64_t stop = 1; stop <= count; ++stop) {
      if (!decoder.reset().has_value()) { return false; }
      collector log{ .stop_ = stop, .action_ = trace::control::cancel };
      auto const step = decoder.step(input, true, output, work, log);
      if (!step.has_value() || *step.value_if() != step_status::cancelled || !decoder.observation().cancelled_
          || decoder.progress().complete_ || decoder.step({}, false, {}, 1, log).has_value() || log.calls_ != stop) {
        return false;
      }
    }
    if (!decoder.reset().has_value()) { return false; }
    collector terminal{ .stop_ = truncated, .action_ = trace::control::cancel };
    auto const cancelled = decoder.step(short_input, true, output, work, terminal);
    if (!cancelled.has_value() || *cancelled.value_if() != step_status::cancelled || terminal.calls_ != truncated
        || !decoder.observation().error_.has_value() || !decoder.observation().cancelled_
        || decoder.progress().complete_) {
      return false;
    }
    if (!decoder.reset().has_value()) { return false; }
    collector log{};
    auto const done = decoder.step(input, true, output, work, log);
    return done.has_value() && *done.value_if() == step_status::done && log.calls_ == count;
  }
}// namespace observation

inline auto trace_checks() noexcept -> int
{
  // NOLINTBEGIN(cppcoreguidelines-avoid-magic-numbers,readability-magic-numbers) Wire vectors and designated exit
  // codes.
  constexpr std::array<unsigned char, 5> raw{ 0x72, 4, 0x0c, 8, 0 };
  constexpr std::array<unsigned char, 9> zlib_wire{ 0x78, 0x9c, 0x73, 4, 0, 0, 66, 0, 66 };
  constexpr std::array<unsigned char, 21> gzip_wire{
    0x1f, 0x8b, 8, 0, 0, 0, 0, 0, 0, 0xff, 0x73, 4, 0, 0x8b, 0x9e, 0xd9, 0xd3, 1, 0, 0, 0
  };
  deflate::decoder decoder;
  std::array<std::byte, 4> output{};
  unsigned exact = 0;
  auto inspect = [&](trace::event const &event) noexcept -> trace::control {
    if (auto const *token = std::get_if<trace::token>(&event.data_)) {
      if (token->operation_ == trace::operation::literal && event.bits_ == trace::interval{ .begin_ = 3, .end_ = 11 }
          && token->literal_length_.bits_ == event.bits_ && event.bytes_ == trace::interval{ .begin_ = 0, .end_ = 1 }) {
        ++exact;
      }
      if (token->operation_ == trace::operation::match && event.bits_ == trace::interval{ .begin_ = 21, .end_ = 33 }
          && token->literal_length_.bits_ == trace::interval{ .begin_ = 21, .end_ = 28 }
          && token->distance_code_.bits_ == trace::interval{ .begin_ = 28, .end_ = 33 }
          && event.bytes_ == trace::interval{ .begin_ = 1, .end_ = 4 }
          && token->source_ == trace::interval{ .begin_ = 0, .end_ = 3 }) {
        ++exact;
      }
    }
    return trace::control::proceed;
  };
  if (!decoder.reset().has_value()
      || !decoder.step(std::as_bytes(std::span(raw)), true, output, 512, inspect).has_value()
      || !decoder.progress().complete_ || exact != 2) {
    return 63;
  }
  if (!observation::exercise<deflate::decoder>(raw)) { return 60; }
  if (!observation::exercise<zlib::decoder>(zlib_wire)) { return 61; }
  if (!observation::exercise<gzip::decoder>(gzip_wire)) { return 62; }
  return 0;
  // NOLINTEND(cppcoreguidelines-avoid-magic-numbers,readability-magic-numbers)
}
}// namespace dacoexec::test
#endif
