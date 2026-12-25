#include <algorithm>
#include <array>
#include <catch2/catch_test_macros.hpp>
#include <cstddef>
#include <cstdint>
#include <dacoexec/decoder.hpp>
#include <dacoexec/deflate_decoder.hpp>
#include <dacoexec/detail/codec/step.hpp>
#include <dacoexec/detail/codec/trace.hpp>
#include <dacoexec/errc.hpp>
#include <dacoexec/result.hpp>
#include <dacoexec/trace.hpp>
#include <iterator>
#include <limits>
#include <span>
#include <variant>
#include <vector>

namespace {
namespace tr = dacoexec::trace;
}

TEST_CASE("Trace records distinguish parent extents, empty output, unknown offsets and overlapping copies", "[trace]")
{
  using dacoexec::failure;
  using dacoexec::errc;
  using dacoexec::field;
  static_assert(tr::revision == 1);
  constexpr tr::event block{ .sequence_ = 3,
    .member_ = 1,
    .block_ = 2,
    .bits_ = { .begin_ = 18, .end_ = 40 },
    .bytes_ = { .begin_ = 1, .end_ = 4 },
    .data_ = tr::scope{ .layer_ = tr::layer::block, .boundary_ = tr::boundary::end } };
  constexpr tr::event flags{ .sequence_ = 1,
    .member_ = 1,
    .block_ = 2,
    .bits_ = { .begin_ = 18, .end_ = 19 },
    .bytes_ = { .begin_ = 1, .end_ = 1 },
    .data_ = tr::field_value{ .part_ = tr::part::final_block, .value_ = 1 } };
  constexpr tr::event match{ .sequence_ = 2,
    .member_ = 1,
    .block_ = 2,
    .bits_ = { .begin_ = 21, .end_ = 33 },
    .bytes_ = { .begin_ = 1, .end_ = 4 },
    .data_ = tr::token{ .operation_ = tr::operation::match,
      .length_ = 3,
      .literal_length_ = { .value_ = 257,
        .bits_ = { .begin_ = 21, .end_ = 28 },
        .extra_ = { .begin_ = 28, .end_ = 28 } },
      .distance_code_ = { .value_ = 0, .bits_ = { .begin_ = 28, .end_ = 33 }, .extra_ = { .begin_ = 33, .end_ = 33 } },
      .distance_ = 1,
      .source_ = { .begin_ = 0, .end_ = 3 } } };
  constexpr tr::event check{ .sequence_ = 4,
    .member_ = 1,
    .block_ = 0,
    .bits_ = { .begin_ = 40, .end_ = 72 },
    .bytes_ = { .begin_ = 0, .end_ = 4 },
    .data_ = tr::integrity{ .part_ = tr::part::crc32, .expected_ = 5, .computed_ = 6 } };
  constexpr tr::event failed{ .sequence_ = 5,
    .member_ = 0,
    .block_ = 0,
    .bits_ = { .begin_ = 0, .end_ = 72 },
    .bytes_ = { .begin_ = 0, .end_ = 4 },
    .data_ = tr::end{ failure{ errc::numeric_overflow, field::input } } };
  CHECK(block.bits_.begin_ == flags.bits_.begin_);
  CHECK(flags.bytes_.begin_ == flags.bytes_.end_);
  auto const *token = std::get_if<tr::token>(&match.data_);
  REQUIRE(token);
  CHECK(token->literal_length_.bits_.end_ == token->distance_code_.bits_.begin_);
  CHECK(token->source_.end_ > match.bytes_.begin_);
  CHECK_FALSE(std::get_if<tr::integrity>(&check.data_)->passed());
  auto const diagnostic = std::get_if<tr::end>(&failed.data_)->error_;
  CHECK_FALSE(diagnostic.value_or(failure{ errc::invalid_state, field::session, 0 }).has_offset_);
}

TEST_CASE("Observed steps borrow a nonthrowing callback for only the current call", "[trace]")
{
  using dacoexec::step_status;
  using dacoexec::errc;
  static_assert(!tr::observer<decltype([](tr::event const &) -> tr::control { return tr::control::proceed; })>);
  static_assert(!tr::observer<decltype([](tr::event const &) noexcept -> bool { return true; })>);
  static_assert(!tr::observer<decltype([](tr::event &) noexcept -> tr::control { return tr::control::proceed; })>);
  constexpr std::array wire{ std::byte{ 3 }, std::byte{ 0 } };
  dacoexec::deflate::decoder decoder;
  REQUIRE(decoder.reset().has_value());
  {
    unsigned called = 0;
    auto first = [&](tr::event const &) noexcept -> tr::control {
      ++called;
      return tr::control::proceed;
    };
    auto const status = decoder.step({}, false, {}, 1, first);
    REQUIRE(status.has_value());
    CHECK(*status.value_if() == step_status::need_input);
    CHECK(called == 1);
  }
  unsigned ends = 0;
  auto second = [&](tr::event const &record) noexcept -> tr::control {
    if (std::holds_alternative<tr::end>(record.data_)) { ++ends; }
    return tr::control::proceed;
  };
  auto const status = decoder.step(wire, true, {}, 100, second);
  REQUIRE(status.has_value());
  CHECK(*status.value_if() == step_status::done);
  CHECK(ends == 1);
  REQUIRE(decoder.reset().has_value());
  REQUIRE(decoder.step({}, false, {}, 1).has_value());
  auto const mixed = decoder.step(wire, true, {}, 100, second);
  REQUIRE(mixed.error_if());
  CHECK(mixed.error_if()->code_ == errc::invalid_argument);
  CHECK(ends == 1);
}

TEST_CASE("Suppression counts omitted events across yields while cancellation stops the session", "[trace]")
{
  using dacoexec::step_status;
  constexpr std::array wire{ std::byte{ 3 }, std::byte{ 0 } };
  dacoexec::deflate::decoder decoder;
  std::array<tr::event, 1> records{};
  unsigned calls = 0;
  auto suppress = [&](tr::event const &event) noexcept -> tr::control {
    ++calls;
    records.front() = event;
    return tr::control::suppress;
  };
  REQUIRE(decoder.reset().has_value());
  auto input = std::span(wire).subspan(0);
  constexpr auto maximum_steps = 100U;
  for (unsigned call = 0; call < maximum_steps; ++call) {
    auto const status = decoder.step(input, true, {}, 1, suppress);
    REQUIRE(status.has_value());
    input = input.subspan(decoder.progress().consumed_);
    if (*status.value_if() == step_status::done) { break; }
  }
  CHECK(decoder.progress().complete_);
  CHECK(calls == 1);
  CHECK(records.front().sequence_ == 1);
  auto const report = decoder.observation();
  CHECK(report.first_omitted_ == 2);
  CHECK(report.omitted_ == report.records_ - 1);
  CHECK_FALSE(report.error_);
  REQUIRE(decoder.reset().has_value());
  auto cancel = [&](tr::event const &) noexcept -> tr::control {
    ++calls;
    return tr::control::cancel;
  };
  auto const stopped = decoder.step(wire, true, {}, 100, cancel);
  REQUIRE(stopped.has_value());
  CHECK(*stopped.value_if() == step_status::cancelled);
  CHECK(decoder.observation().cancelled_);
  CHECK(decoder.progress().input_bytes_ == 0);
  CHECK_FALSE(decoder.step(wire, true, {}, 100, cancel).has_value());
  CHECK(calls == 2);
  REQUIRE(decoder.reset().has_value());
  CHECK_FALSE(decoder.observation().cancelled_);
  CHECK(decoder.observation().records_ == 0);
}

TEST_CASE("A trace sequence cannot wrap", "[trace]")
{
  namespace codec = dacoexec::detail::codec;
  codec::session state;
  tr::summary report{};
  report.records_ = std::numeric_limits<std::uint64_t>::max();
  bool called = false;
  auto observer = [&](tr::event const &) noexcept -> tr::control {
    called = true;
    return tr::control::proceed;
  };
  codec::trace_io const pages({ .state_ = state, .input_ = {}, .output_ = {} }, report, observer);
  pages.emit(0, 0, {}, {}, tr::end{});
  auto const status = pages.finish(codec::step_result::success(dacoexec::step_status::done));
  REQUIRE(status.error_if());
  CHECK(status.error_if()->code_ == dacoexec::errc::numeric_overflow);
  CHECK_FALSE(called);
}

// Hand-packed wire values, bit positions and bounded test collector capacities.
// NOLINTBEGIN(cppcoreguidelines-avoid-magic-numbers,readability-magic-numbers)
namespace {
struct capture
{
  std::vector<tr::event> events_ = std::vector<tr::event>(1024);
  std::size_t count_ = 0;
  dacoexec::decode_progress progress_{};
  tr::summary report_{};

  auto operator()(tr::event const &event) noexcept -> tr::control
  {
    if (count_ == events_.size()) { return tr::control::cancel; }
    events_.at(count_++) = event;
    return tr::control::proceed;
  }
};

struct schedule
{
  std::size_t split_ = std::numeric_limits<std::size_t>::max();
  std::size_t page_ = 4096;
  std::uint64_t cap_ = 65536;
  dacoexec::work_quota work_ = 1048576;
};

template<class Decoder = dacoexec::deflate::decoder>
auto observe(std::span<unsigned char const> wire, schedule options = {}) -> capture
{
  capture log;
  Decoder decoder;
  REQUIRE(decoder.reset({ .max_output_bytes_ = options.cap_ }).has_value());
  auto const input = std::as_bytes(wire);
  auto const split = std::min(input.size(), options.split_);
  bool final = split == input.size();
  auto next = input.first(split);
  std::array<std::byte, 4096> output{};
  for (unsigned call = 0; call < 1048576; ++call) {
    auto const step = decoder.step(next, final, std::span(output).first(options.page_), options.work_, log);
    auto const progress = decoder.progress();
    next = next.subspan(progress.consumed_);
    if (!step.has_value() || *step.value_if() == dacoexec::step_status::done) {
      log.report_ = decoder.observation();
      log.progress_ = progress;
      log.events_.resize(log.count_);
      REQUIRE(log.report_.records_ == log.events_.size());
      for (std::size_t index = 0; index < log.count_; ++index) {
        REQUIRE(log.events_.at(index).sequence_ == index + 1);
      }
      return log;
    }
    REQUIRE(*step.value_if() != dacoexec::step_status::cancelled);
    if (*step.value_if() == dacoexec::step_status::need_input) {
      REQUIRE(!final);
      next = input.subspan(split);
      final = true;
    }
  }
  FAIL("Trace did not terminate");
}

auto fields(capture const &log) -> std::vector<tr::event>
{
  std::vector<tr::event> result;
  std::ranges::copy_if(log.events_, std::back_inserter(result), [](auto const &event) -> bool {
    return std::holds_alternative<tr::field_value>(event.data_);
  });
  return result;
}

void check_field(tr::event const &event, tr::part expected, tr::interval bits, unsigned value)
{
  CHECK(event.bits_ == bits);
  CHECK(event.bytes_.begin_ == event.bytes_.end_);
  auto const *data = std::get_if<tr::field_value>(&event.data_);
  REQUIRE(data);
  CHECK(data->part_ == expected);
  CHECK(data->value_ == value);
}
}// namespace

TEST_CASE("DEFLATE fields use logical bit positions including nonzero padding", "[trace]")
{
  for (auto last : { 0U, 252U }) {
    std::array<unsigned char, 2> const wire{ 3, static_cast<unsigned char>(last) };
    auto const log = observe(wire);
    REQUIRE(log.progress_.complete_);
    auto const parts = fields(log);
    REQUIRE(parts.size() == 4);
    check_field(parts.at(0), tr::part::final_block, { .begin_ = 0, .end_ = 1 }, 1);
    check_field(parts.at(1), tr::part::block_type, { .begin_ = 1, .end_ = 3 }, 1);
    check_field(parts.at(2), tr::part::end_of_block, { .begin_ = 3, .end_ = 10 }, 256);
    check_field(parts.at(3), tr::part::padding, { .begin_ = 10, .end_ = 16 }, last >> 2U);
    for (auto const &event : log.events_) { CHECK(event.bytes_ == tr::interval{}); }
    for (std::size_t split = 0; split <= wire.size(); ++split) {
      CHECK(observe(wire, { .split_ = split, .page_ = 1, .work_ = 1 }).events_ == log.events_);
    }
  }
}

TEST_CASE("Stored blocks emit one extent independent of page boundaries", "[trace]")
{
  using bytes = std::vector<unsigned char>;
  for (auto const &wire : std::vector<bytes>{ { 1, 0, 0, 255, 255 }, { 249, 3, 0, 252, 255, 1, 2, 3 } }) {
    auto const log = observe(wire);
    REQUIRE(log.progress_.complete_);
    auto const size = wire.size() - 5;
    auto const parts = fields(log);
    REQUIRE(parts.size() == 5);
    check_field(parts.at(2), tr::part::alignment, { .begin_ = 3, .end_ = 8 }, wire.front() >> 3U);
    check_field(parts.at(3), tr::part::stored_length, { .begin_ = 8, .end_ = 24 }, wire.at(1));
    check_field(parts.at(4), tr::part::stored_complement, { .begin_ = 24, .end_ = 40 }, 65535U - wire.at(1));
    unsigned tokens = 0;
    for (auto const &event : log.events_) {
      if (auto const *token = std::get_if<tr::token>(&event.data_)) {
        ++tokens;
        CHECK(token->operation_ == tr::operation::stored);
        CHECK(token->length_ == size);
        CHECK(event.bits_ == tr::interval{ 40, wire.size() * 8 });
        CHECK(event.bytes_ == tr::interval{ 0, size });
      }
    }
    CHECK(tokens == 1);
    for (std::size_t split = 0; split <= wire.size(); ++split) {
      CHECK(observe(wire, { .split_ = split, .page_ = 1, .work_ = 1 }).events_ == log.events_);
    }
  }
}

// NOLINTEND(cppcoreguidelines-avoid-magic-numbers,readability-magic-numbers)
