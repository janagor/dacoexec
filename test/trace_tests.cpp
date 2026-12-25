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
#include <dacoexec/gzip_decoder.hpp>
#include <dacoexec/result.hpp>
#include <dacoexec/trace.hpp>
#include <dacoexec/zlib_decoder.hpp>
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
  std::vector<unsigned> storage_ = std::vector<unsigned>(4096);
  std::size_t used_ = 0;
  std::size_t count_ = 0;
  capture() = default;
  capture(capture const &) = delete;
  auto operator=(capture const &) -> capture & = delete;
  capture(capture &&) = default;
  auto operator=(capture &&) -> capture & = default;
  ~capture() = default;
  dacoexec::decode_progress progress_{};
  tr::summary report_{};

  auto operator()(tr::event const &event) noexcept -> tr::control
  {
    if (count_ == events_.size()) { return tr::control::cancel; }
    auto &saved = events_.at(count_++);
    saved = event;
    if (auto *table = std::get_if<tr::table>(&saved.data_)) {
      if (table->widths_.size() > storage_.size() - used_) { return tr::control::cancel; }
      auto widths = std::span(storage_).subspan(used_, table->widths_.size());
      std::ranges::copy(table->widths_, widths.begin());
      used_ += widths.size();
      table->widths_ = widths;
    }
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

namespace {
auto rebuild(capture const &log) -> unsigned
{
  std::array<unsigned, 19> widths{};
  std::vector<unsigned> combined;
  std::size_t literals = 0;
  std::size_t distances = 0;
  unsigned tables = 0;
  unsigned repeat = 0;
  unsigned crossing = 0;
  for (auto const &event : log.events_) {
    if (auto const *data = std::get_if<tr::field_value>(&event.data_)) {
      auto const value = static_cast<unsigned>(data->value_);
      if (data->part_ == tr::part::hlit) { literals = 257 + value; }
      if (data->part_ == tr::part::hdist) { distances = 1 + value; }
      if (data->part_ == tr::part::ordered_width) {
        CHECK(event.bits_.end_ - event.bits_.begin_ == 3);
        widths.at(data->index_) = value;
      }
      if (data->part_ == tr::part::width_symbol) {
        CHECK(data->index_ == combined.size());
        if (value < 16) {
          combined.push_back(value);
        } else {
          repeat = value;
        }
      }
      if (data->part_ == tr::part::repeat_extra) {
        REQUIRE(repeat >= 16);
        CHECK(data->index_ == combined.size());
        CHECK(event.bits_.end_ - event.bits_.begin_ == std::array{ 2U, 3U, 7U }.at(repeat - 16));
        auto const count = value + (repeat == 18 ? 11U : 3U);
        if (combined.size() < literals && combined.size() + count > literals) { crossing = repeat; }
        if (repeat == 16) { REQUIRE(!combined.empty()); }
        auto const width = repeat == 16 ? combined.back() : 0U;
        combined.insert(combined.end(), count, width);
        repeat = 0;
      }
    }
    if (auto const *table = std::get_if<tr::table>(&event.data_)) {
      CHECK(!table->fixed_);
      CHECK(event.bits_.begin_ == event.bits_.end_);
      ++tables;
      if (table->alphabet_ == tr::alphabet::code_length) {
        CHECK(std::ranges::equal(widths, table->widths_));
      } else {
        REQUIRE(combined.size() == literals + distances);
        auto const all = std::span(combined);
        auto const expected =
          table->alphabet_ == tr::alphabet::literal_length ? all.first(literals) : all.last(distances);
        CHECK(std::ranges::equal(expected, table->widths_));
      }
    }
  }
  CHECK(tables == 3);
  return crossing;
}
}// namespace

TEST_CASE("Dynamic traces reconstruct installed widths across the literal and distance boundary", "[trace]")
{
  using bytes = std::vector<unsigned char>;
  std::vector<bytes> const vectors{ { 5, 192, 181, 9, 0, 0, 0, 0, 160, 255, 191, 22 },
    { 13, 193, 181, 9, 0, 0, 0, 0, 160, 255, 191, 54, 0 },
    { 13, 193, 181, 9, 0, 0, 0, 0, 160, 255, 191, 118, 0 },
    { 21, 221, 181, 9, 0, 0, 0, 0, 160, 255, 191, 246, 21 },
    { 237, 192, 181, 9, 0, 0, 0, 0, 160, 255, 191, 246, 18, 1 } };
  for (std::size_t index = 0; index < vectors.size(); ++index) {
    auto const &wire = vectors.at(index);
    auto const log = observe(wire);
    REQUIRE(log.progress_.complete_);
    CHECK(rebuild(log) == std::array{ 0U, 16U, 17U, 18U, 0U }.at(index));
    for (std::size_t split = 0; split <= wire.size(); ++split) {
      CHECK(observe(wire, { .split_ = split, .page_ = 1, .work_ = 1 }).events_ == log.events_);
    }
  }
  constexpr std::array<unsigned char, 4> bad{ 5, 0, 0, 0 };
  auto const rejected = observe(bad);
  CHECK(rejected.report_.error_);
  for (auto const &event : rejected.events_) { CHECK(!std::holds_alternative<tr::table>(event.data_)); }
  constexpr std::array<unsigned char, 2> fixed{ 3, 0 };
  auto const log = observe(fixed);
  unsigned tables = 0;
  for (auto const &event : log.events_) {
    if (auto const *table = std::get_if<tr::table>(&event.data_)) {
      ++tables;
      CHECK(table->fixed_);
      CHECK(table->widths_.empty());
      CHECK(event.bits_ == tr::interval{ 3, 3 });
    }
  }
  CHECK(tables == 2);
}

namespace {
auto tokens(capture const &log) -> std::vector<tr::event>
{
  std::vector<tr::event> result;
  std::ranges::copy_if(log.events_, std::back_inserter(result), [](auto const &event) -> bool {
    return std::holds_alternative<tr::token>(event.data_);
  });
  return result;
}
}// namespace

TEST_CASE("Two fixed blocks identify every bit and a distance-one copy of its own prefix", "[trace]")
{
  constexpr std::array<unsigned char, 5> wire{ 0x72, 4, 0x0c, 8, 0 };
  auto const log = observe(wire);
  REQUIRE(log.progress_.complete_);
  auto const parts = fields(log);
  REQUIRE(parts.size() == 6);
  check_field(parts.at(0), tr::part::final_block, { .begin_ = 0, .end_ = 1 }, 0);
  check_field(parts.at(1), tr::part::block_type, { .begin_ = 1, .end_ = 3 }, 1);
  check_field(parts.at(2), tr::part::end_of_block, { .begin_ = 11, .end_ = 18 }, 256);
  check_field(parts.at(3), tr::part::final_block, { .begin_ = 18, .end_ = 19 }, 1);
  check_field(parts.at(4), tr::part::block_type, { .begin_ = 19, .end_ = 21 }, 1);
  check_field(parts.at(5), tr::part::end_of_block, { .begin_ = 33, .end_ = 40 }, 256);
  auto const operations = tokens(log);
  REQUIRE(operations.size() == 2);
  auto const &literal = operations.front();
  auto const &copy = operations.back();
  CHECK(literal.block_ == 1);
  CHECK(literal.bits_ == tr::interval{ 3, 11 });
  CHECK(literal.bytes_ == tr::interval{ 0, 1 });
  CHECK(std::get<tr::token>(literal.data_).literal_length_.value_ == 'A');
  CHECK(copy.block_ == 2);
  CHECK(copy.bits_ == tr::interval{ 21, 33 });
  CHECK(copy.bytes_ == tr::interval{ 1, 4 });
  auto const &token = std::get<tr::token>(copy.data_);
  CHECK(token.literal_length_ == tr::symbol{ 257, { 21, 28 }, { 28, 28 } });
  CHECK(token.distance_code_ == tr::symbol{ 0, { 28, 33 }, { 33, 33 } });
  CHECK(token.source_ == tr::interval{ 0, 3 });
  CHECK(token.distance_ == 1);
  CHECK(token.length_ == 3);
  for (std::size_t split = 0; split <= wire.size(); ++split) {
    CHECK(observe(wire, { .split_ = split, .page_ = 1, .work_ = 1 }).events_ == log.events_);
  }
  auto const limited = observe(wire, { .cap_ = 3 });
  CHECK(limited.progress_.decoded_bytes_ == 1);
  CHECK(tokens(limited).size() == 1);
  CHECK(std::get<tr::end>(limited.events_.back().data_).error_
        == dacoexec::failure{ dacoexec::errc::output_limit_exceeded, dacoexec::field::match_length, 21 });
}

TEST_CASE("Trace match extensions and checked history cover the full 32 KiB window", "[trace]")
{
  constexpr std::array<unsigned char, 4> extra{ 0x73, 0xc4, 6, 0 };
  auto const operations = tokens(observe(extra));
  REQUIRE(operations.size() == 2);
  auto const &match = std::get<tr::token>(operations.back().data_);
  CHECK(match.literal_length_ == tr::symbol{ 269, { 11, 18 }, { 18, 20 } });
  CHECK(match.length_ == 20);

  std::vector<unsigned char> wire{ 0, 1, 128, 254, 127, 0, 'X', 'Y', 'Z' };
  wire.resize(5 + 32768 + 1);
  auto const start = wire.size() * 8;
  wire.insert(wire.end(), { 3, 0xde, 0xff, 0x0f, 0 });
  auto const long_copy = tokens(observe(wire));
  REQUIRE(long_copy.size() == 2);
  auto const &full = std::get<tr::token>(long_copy.back().data_);
  CHECK(full.distance_ == 32768);
  CHECK(full.distance_code_ == tr::symbol{ 29, { start + 10, start + 15 }, { start + 15, start + 28 } });
  CHECK(full.source_ == tr::interval{ 1, 4 });
}

TEST_CASE("Rejected matches retain the terminal diagnostic after suppression", "[trace]")
{
  constexpr std::array<unsigned char, 3> wire{ 3, 2, 0 };
  auto const log = observe(wire);
  CHECK(tokens(log).empty());
  auto const error = std::get<tr::end>(log.events_.back().data_).error_;
  CHECK(error == dacoexec::failure{ dacoexec::errc::invalid_payload, dacoexec::field::match_distance, 10 });
  dacoexec::deflate::decoder decoder;
  REQUIRE(decoder.reset().has_value());
  auto silence = [](tr::event const &) noexcept -> tr::control { return tr::control::suppress; };
  auto const status = decoder.step(std::as_bytes(std::span(wire)), true, {}, 100, silence);
  REQUIRE(status.error_if());
  CHECK(error == *status.error_if());
  CHECK(decoder.observation().error_ == error);
  CHECK(decoder.observation().omitted_ == log.events_.size() - 1);
}

namespace {
auto integrity_checks(capture const &log) -> std::vector<tr::event>
{
  std::vector<tr::event> result;
  std::ranges::copy_if(log.events_, std::back_inserter(result), [](auto const &event) -> bool {
    return std::holds_alternative<tr::integrity>(event.data_);
  });
  return result;
}
}// namespace

TEST_CASE("Zlib payload and Adler coordinates use wrapper-relative bits", "[trace]")
{
  using decoder = dacoexec::zlib::decoder;
  std::array<unsigned char, 9> wire{ 0x78, 0x9c, 0x73, 4, 0, 0, 66, 0, 66 };
  auto const log = observe<decoder>(wire);
  REQUIRE(log.progress_.complete_);
  CHECK(log.progress_.verified_bytes_ == 1);
  auto const parts = fields(log);
  REQUIRE(parts.size() >= 4);
  check_field(parts.at(0), tr::part::method, { .begin_ = 0, .end_ = 4 }, 8);
  check_field(parts.at(1), tr::part::window, { .begin_ = 4, .end_ = 8 }, 7);
  check_field(parts.at(2), tr::part::flags, { .begin_ = 8, .end_ = 16 }, 0x9c);
  check_field(parts.back(), tr::part::adler32, { .begin_ = 40, .end_ = 72 }, 0x420042);
  auto const plain = tokens(log);
  REQUIRE(plain.size() == 1);
  CHECK(plain.front().bits_ == tr::interval{ 19, 27 });
  auto const checks = integrity_checks(log);
  REQUIRE(checks.size() == 1);
  CHECK(std::get<tr::integrity>(checks.front().data_).passed());
  CHECK(checks.front().bytes_ == tr::interval{ 0, 1 });
  for (std::size_t split = 0; split <= wire.size(); ++split) {
    CHECK(observe<decoder>(wire, { .split_ = split, .page_ = 1, .work_ = 1 }).events_ == log.events_);
  }
  wire.back() ^= 1U;
  auto const damaged = observe<decoder>(wire);
  CHECK(!damaged.progress_.complete_);
  CHECK(damaged.progress_.verified_bytes_ == 0);
  CHECK(!std::get<tr::integrity>(integrity_checks(damaged).at(0).data_).passed());
}

TEST_CASE("Optional gzip fields and per-member integrity preserve absolute positions", "[trace]")
{
  using decoder = dacoexec::gzip::decoder;
  // FEXTRA, FNAME, FCOMMENT, FHCRC followed by a fixed A. Checked with Python gzip.
  constexpr std::array<unsigned char, 31> member{
    31, 139, 8, 30, 0, 0, 0, 0, 0, 255, 2, 0, 1, 2, 65, 0, 66, 0, 150, 105, 115, 4, 0, 139, 158, 217, 211, 1, 0, 0, 0
  };
  std::vector<unsigned char> wire(member.begin(), member.end());
  wire.insert(wire.end(), member.begin(), member.end());
  auto const log = observe<decoder>(wire);
  REQUIRE(log.progress_.complete_);
  CHECK(log.progress_.members_ == 2);
  auto const parts = fields(log);
  REQUIRE(parts.size() >= 9);
  check_field(parts.at(0), tr::part::signature, { .begin_ = 0, .end_ = 16 }, 0x8b1f);
  check_field(parts.at(1), tr::part::method, { .begin_ = 16, .end_ = 24 }, 8);
  check_field(parts.at(2), tr::part::flags, { .begin_ = 24, .end_ = 32 }, 30);
  check_field(parts.at(3), tr::part::metadata, { .begin_ = 32, .end_ = 80 }, 6);
  check_field(parts.at(4), tr::part::extra_length, { .begin_ = 80, .end_ = 96 }, 2);
  check_field(parts.at(5), tr::part::extra, { .begin_ = 96, .end_ = 112 }, 2);
  check_field(parts.at(6), tr::part::name, { .begin_ = 112, .end_ = 128 }, 2);
  check_field(parts.at(7), tr::part::comment, { .begin_ = 128, .end_ = 144 }, 2);
  check_field(parts.at(8), tr::part::header_crc, { .begin_ = 144, .end_ = 160 }, 0x6996);
  auto const plain = tokens(log);
  REQUIRE(plain.size() == 2);
  CHECK(plain.front().member_ == 1);
  CHECK(plain.front().block_ == 1);
  CHECK(plain.front().bits_ == tr::interval{ 163, 171 });
  CHECK(plain.back().member_ == 2);
  CHECK(plain.back().block_ == 2);
  CHECK(plain.back().bits_ == tr::interval{ 411, 419 });
  CHECK(plain.back().bytes_ == tr::interval{ 1, 2 });
  auto const checks = integrity_checks(log);
  REQUIRE(checks.size() == 6);
  for (auto const &event : checks) { CHECK(std::get<tr::integrity>(event.data_).passed()); }
  CHECK(checks.at(4).bits_ == tr::interval{ 432, 464 });
  CHECK(checks.at(4).bytes_ == tr::interval{ 1, 2 });
  unsigned payloads = 0;
  unsigned members = 0;
  for (auto const &event : log.events_) {
    auto const *scope = std::get_if<tr::scope>(&event.data_);
    if (scope == nullptr || scope->boundary_ != tr::boundary::end) { continue; }
    auto const base = (event.member_ - 1) * 248;
    if (scope->layer_ == tr::layer::payload) {
      ++payloads;
      CHECK(event.bits_ == tr::interval{ base + 160, base + 184 });
    }
    if (scope->layer_ == tr::layer::member) {
      ++members;
      CHECK(event.bits_ == tr::interval{ base, base + 248 });
    }
  }
  CHECK(payloads == 2);
  CHECK(members == 2);
  for (std::size_t split = 0; split <= wire.size(); ++split) {
    CHECK(observe<decoder>(wire, { .split_ = split, .page_ = 1, .work_ = 1 }).events_ == log.events_);
  }

  wire.at(54) ^= 1U;
  auto const damaged = observe<decoder>(wire);
  CHECK(!damaged.progress_.complete_);
  CHECK(damaged.progress_.members_ == 1);
  CHECK(damaged.progress_.verified_bytes_ == 1);
  auto const failed = integrity_checks(damaged);
  REQUIRE(failed.size() == checks.size());
  for (std::size_t index = 0; index < checks.size(); ++index) {
    CHECK(std::get<tr::integrity>(failed.at(index).data_).passed() == (index != 4));
  }
  wire.at(18) ^= 1U;
  auto const bad_header = observe<decoder>(wire);
  CHECK(tokens(bad_header).empty());
  CHECK(!std::get<tr::integrity>(integrity_checks(bad_header).at(0).data_).passed());
}

TEST_CASE("Cancellation on a failed Adler check preserves the diagnostic separately", "[trace]")
{
  using dacoexec::step_status;
  constexpr std::array<unsigned char, 9> wire{ 0x78, 0x9c, 0x73, 4, 0, 0, 66, 0, 67 };
  dacoexec::zlib::decoder decoder;
  std::array<std::byte, 1> output{};
  REQUIRE(decoder.reset().has_value());
  bool after = false;
  bool failed = false;
  auto interrupt = [&](tr::event const &event) noexcept -> tr::control {
    if (failed) { after = true; }
    if (auto const *check = std::get_if<tr::integrity>(&event.data_)) {
      failed = !check->passed();
      return tr::control::cancel;
    }
    return tr::control::proceed;
  };
  auto const step = decoder.step(std::as_bytes(std::span(wire)), true, output, 128, interrupt);
  REQUIRE(step.value_if());
  CHECK(*step.value_if() == step_status::cancelled);
  CHECK(failed);
  CHECK(!after);
  CHECK(!decoder.progress().complete_);
  CHECK(decoder.progress().verified_bytes_ == 0);
  CHECK(decoder.observation().error_
        == dacoexec::failure{ dacoexec::errc::checksum_mismatch, dacoexec::field::checksum, 40 });
}

// NOLINTEND(cppcoreguidelines-avoid-magic-numbers,readability-magic-numbers)
