#include "../src/encoder_driver.hpp"
#include "support/host_io.hpp"
#include <algorithm>
#include <array>
#include <catch2/catch_test_macros.hpp>
#include <cstddef>
#include <cstdint>
#include <dacoexec/detail/codec/encode_io.hpp>
#include <dacoexec/encoder.hpp>
#include <dacoexec/errc.hpp>
#include <dacoexec/result.hpp>
#include <limits>
#include <span>
#include <stop_token>

namespace {
using dacoexec::errc;
using dacoexec::field;
using dacoexec::failure;
using dacoexec::result;
using dacoexec::encode_status;
using dacoexec::read_result;
using dacoexec::write_result;
namespace codec = dacoexec::detail::codec;

struct options
{
  std::size_t block_size_ = 2;
  std::uint64_t max_input_bytes_ = 4;
  std::uint64_t max_output_bytes_ = 4;
};

template<class Output> struct copy_encoder
{
  Output output_;

  static auto start() -> result<void> { return result<void>::success(); }

  auto write(std::span<std::byte const> input, bool /*final*/) -> result<void> { return output_.write(input); }

  static auto finish(dacoexec::encode_statistics & /*stats*/) -> result<void> { return result<void>::success(); }
};

auto copy_blocks(auto &source, auto &sink, options limits = {}, std::stop_token const &stop = {})
  -> codec::encode_result
{
  return codec::encode_stream(source, sink, limits, stop, { .maximum_ = 4 }, [](auto &output) -> auto {
    return copy_encoder{ .output_ = output };
  });
}
}// namespace

TEST_CASE("Native encoding stops on the first host failure or invalid read", "[encoder]")
{
  using dacoexec::test::page_source;
  using dacoexec::test::bounded_sink;
  constexpr std::array input{ std::byte{ 1 }, std::byte{ 2 }, std::byte{ 3 }, std::byte{ 4 } };
  std::array<std::byte, 4> output{};
  page_source failed{ .remaining_ = std::span(input).first(2), .fail_ = true };
  bounded_sink full{ .storage_ = output };
  CHECK(*copy_blocks(failed, full).error_if() == failure{ errc::io_error, field::input });
  CHECK(failed.calls_ == 2);
  CHECK(full.accepted_ == 2);
  for (auto size : { 0U, 1U }) {
    page_source source{ .remaining_ = input };
    bounded_sink short_sink{ .storage_ = std::span(output).first(size) };
    CHECK(*copy_blocks(source, short_sink).error_if() == failure{ errc::io_error, field::output });
    CHECK(source.calls_ == 1);
    CHECK(short_sink.calls_ == 1);
    CHECK(short_sink.accepted_ == size);
    CHECK(std::ranges::equal(std::span(output).first(size), std::span(input).first(size)));
  }
  for (auto count : { 0U, 3U }) {
    auto invalid = [count](auto /*page*/) -> read_result { return read_result{ .count_ = count }; };
    CHECK(*copy_blocks(invalid, full).error_if() == failure{ errc::invalid_argument, field::input });
  }
}

TEST_CASE("A native stop request cancels between blocks without claiming completion", "[encoder]")
{
  std::stop_source stop;
  std::array<std::byte, 4> input{};
  dacoexec::client::encode_reader source(input);
  auto sink = [&](auto bytes) -> write_result {
    CHECK(stop.request_stop());
    return write_result{ .accepted_ = bytes.size() };
  };
  auto const cancelled = copy_blocks(source, sink, {}, stop.get_token());
  REQUIRE(cancelled.value_if());
  CHECK(cancelled.value_if()->status_ == encode_status::cancelled);
  CHECK(cancelled.value_if()->input_bytes_ == 2);
  CHECK(cancelled.value_if()->output_bytes_ == 2);
  CHECK(cancelled.value_if()->frames_ == 1);
  CHECK_FALSE(dacoexec::client::require_complete(cancelled).has_value());
  auto const early = copy_blocks(source, sink, {}, stop.get_token());
  REQUIRE(early.value_if());
  CHECK(early.value_if()->status_ == encode_status::cancelled);
  CHECK(early.value_if()->input_bytes_ == 0);
}

TEST_CASE("Native I/O checks full writes, overreports and cumulative overflow", "[encoder]")
{
  std::array<std::byte, 2> bytes{};
  auto sink = [](auto data) -> write_result { return write_result{ .accepted_ = data.size(), .failed_ = true }; };
  std::uint64_t total = 0;
  constexpr auto maximum = std::numeric_limits<std::uint64_t>::max();
  codec::encode_output writer{ sink, maximum, total };
  CHECK(*writer.write(bytes).error_if() == failure{ errc::io_error, field::output });
  CHECK(total == bytes.size());
  total = maximum - 1;
  CHECK(*writer.write(bytes).error_if() == failure{ errc::numeric_overflow, field::output });
  CHECK(total == maximum - 1);
  auto invalid = [](auto data) -> write_result { return write_result{ .accepted_ = data.size() + 1 }; };
  total = 0;
  codec::encode_output broken{ invalid, maximum, total };
  CHECK(*broken.write(bytes).error_if() == failure{ errc::invalid_argument, field::output });
  CHECK(total == 0);
}
