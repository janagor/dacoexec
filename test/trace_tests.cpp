#include <catch2/catch_test_macros.hpp>
#include <dacoexec/errc.hpp>
#include <dacoexec/result.hpp>
#include <dacoexec/trace.hpp>
#include <variant>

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
