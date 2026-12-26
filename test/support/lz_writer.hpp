#ifndef DACOEXEC_TEST_LZ_WRITER_HPP
#define DACOEXEC_TEST_LZ_WRITER_HPP
#include "host_io.hpp"
#include <algorithm>
#include <catch2/catch_test_macros.hpp>
#include <cstddef>
#include <dacoexec/encoder.hpp>
#include <dacoexec/result.hpp>
#include <span>
#include <stop_token>
#include <vector>

namespace dacoexec::test {
template<class Options>
void check_lz_writer(std::span<std::byte const> plain, std::span<std::byte const> expected, Options options = {})
{
  auto const run = [&](Options configured,
                     std::size_t capacity,
                     bool fail = false,
                     std::stop_token const &stop = {}) -> result<encode_statistics> {
    page_source source{ .remaining_ = plain, .fail_ = fail };
    std::vector<std::byte> output(capacity);
    bounded_sink sink{ .storage_ = output };
    auto const status = [&] {
      if constexpr (requires { encode_block(source, sink, configured, stop); }) {
        return encode_block(source, sink, configured, stop);
      } else {
        return encode(source, sink, configured, stop);
      }
    }();
    if (auto const *stats = status.value_if(); stats && stats->status_ == encode_status::complete) {
      CHECK(std::ranges::equal(output, expected));
      CHECK(stats->input_bytes_ == plain.size());
      CHECK(stats->output_bytes_ == expected.size());
      CHECK(stats->blocks_ == 1);
    }
    return status;
  };
  options.max_input_bytes_ = plain.size();
  options.max_output_bytes_ = expected.size();
  auto const complete = run(options, expected.size());
  REQUIRE(complete.value_if());
  CHECK(complete.value_if()->status_ == encode_status::complete);
  auto const reject = [&](auto status, errc code) -> void {
    REQUIRE(status.error_if());
    CHECK(status.error_if()->code_ == code);
  };
  reject(run(options, expected.size(), true), errc::io_error);
  reject(run(options, expected.size() - 1), errc::io_error);
  auto short_input = options;
  --short_input.max_input_bytes_;
  reject(run(short_input, expected.size()), errc::input_limit_exceeded);
  auto short_output = options;
  --short_output.max_output_bytes_;
  reject(run(short_output, expected.size()), errc::output_limit_exceeded);
  std::stop_source const stop;
  stop.request_stop();
  auto const cancelled = run(options, 0, false, stop.get_token());
  REQUIRE(cancelled.value_if());
  CHECK(cancelled.value_if()->status_ == encode_status::cancelled);
}
}// namespace dacoexec::test
#endif
