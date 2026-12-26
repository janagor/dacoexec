#ifndef DACOEXEC_TEST_NATIVE_ENCODE_HPP
#define DACOEXEC_TEST_NATIVE_ENCODE_HPP
#include "../archive_contract.hpp"
#include "archive_cases.hpp"
#include "encode_cases.hpp"
#include "host_io.hpp"
#include <algorithm>
#include <catch2/catch_test_macros.hpp>
#include <cstddef>
#include <dacoexec/encoder.hpp>
#include <dacoexec/errc.hpp>
#include <dacoexec/result.hpp>
#include <random>
#include <span>
#include <stop_token>

namespace dacoexec::test {
template<class Decoder, class Options>
void check_native_writer(archive::known_archives const &known, Options configured = {})
{
  using archive::bytes;
  constexpr std::size_t small = 257;
  constexpr unsigned seed = 42;
  constexpr unsigned alphabet_size = 256;
  std::mt19937 engine{ seed };
  bytes random((2 * small) + 1);
  std::ranges::generate(random, [&]() -> std::byte { return static_cast<std::byte>(engine() % alphabet_size); });
  bytes alphabet;
  for (unsigned index = 0; index != alphabet_size; ++index) { alphabet.push_back(static_cast<std::byte>(index)); }
  CHECK(encode_bytes<Options>(bytes{}, configured) == known.empty_);
  CHECK(encode_bytes<Options>(bytes{ known.raw_.at(archive::archive_header + archive::frame_header) }, configured)
        == known.raw_);
  CHECK(encode_bytes<Options>(known.plain_, configured) == known.compressed_);
  for (auto size : { std::size_t{ 1 }, small, archive::default_block, archive::max_block }) {
    for (auto const *input : { &random, &alphabet }) {
      auto options = configured;
      options.block_size_ = size;
      auto const wire = encode_bytes<Options>(*input, options);
      CHECK(valid_archive<Decoder>(wire, { input->size(), input->size() }) == *input);
    }
  }
  auto const run =
    [&](Options options, std::size_t capacity, std::stop_token const &stop = {}) -> result<encode_statistics> {
    page_source source{ .remaining_ = known.plain_ };
    bytes output(capacity);
    bounded_sink sink{ .storage_ = output };
    auto const status = encode(source, sink, options, stop);
    if (status.has_value() && status.value_if()->status_ == encode_status::complete) {
      CHECK(output == known.compressed_);
      CHECK(status.value_if()->frames_ == 1);
      CHECK(status.value_if()->input_bytes_ == known.plain_.size());
      CHECK(status.value_if()->output_bytes_ == capacity);
    }
    return status;
  };
  auto const count = known.plain_.size();
  auto const size = known.compressed_.size();
  auto exact = configured;
  exact.block_size_ = count;
  exact.max_input_bytes_ = count;
  exact.max_output_bytes_ = size;
  auto const complete = run(exact, size);
  REQUIRE(complete.has_value());
  CHECK(complete.value_if()->status_ == encode_status::complete);
  auto const check_error = [&](Options options, std::size_t cap, errc expected) -> void {
    if constexpr (requires { options.coder_; }) { options.coder_ = configured.coder_; }
    auto const status = run(options, cap);
    REQUIRE(status.error_if());
    CHECK(status.error_if()->code_ == expected);
  };
  check_error({ .block_size_ = 0 }, size, errc::invalid_argument);
  check_error({ .block_size_ = archive::max_block + 1 }, size, errc::invalid_argument);
  check_error({ .max_input_bytes_ = count - 1 }, size, errc::input_limit_exceeded);
  check_error({ .max_output_bytes_ = size - 1 }, size, errc::output_limit_exceeded);
  check_error(exact, size - 1, errc::io_error);
  std::stop_source const stop;
  stop.request_stop();
  auto const cancelled = run(exact, size, stop.get_token());
  REQUIRE(cancelled.has_value());
  CHECK(cancelled.value_if()->status_ == encode_status::cancelled);
}
}// namespace dacoexec::test
#endif
