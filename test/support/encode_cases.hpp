// Native fixture clients adapt byte ranges and require complete, checked results.
#ifndef DACOEXEC_TEST_ENCODE_CASES_HPP
#define DACOEXEC_TEST_ENCODE_CASES_HPP

#include "../../src/encoder_driver.hpp"
#include "sink.hpp"
#include <cstddef>
#include <dacoexec/encoder.hpp>
#include <dacoexec/result.hpp>
#include <iterator>
#include <span>
#include <stdexcept>
#include <utility>
#include <vector>

namespace dacoexec::test {
template<class Options, class Source, class Destination>
// NOLINTNEXTLINE(cppcoreguidelines-missing-std-forward) The reader borrows the source for this call.
auto write_stream(Source &&source, Destination &&destination, Options options) -> result<encode_statistics>
{
  client::encode_reader reader(source);
  return with_byte_sink(std::forward<Destination>(destination), [&](auto &sink) -> result<encode_statistics> {
    auto output = [&](std::span<std::byte const> bytes) -> write_result {
      auto const offered = bytes.size();
      if (!detail::io::write_bytes(sink, bytes).has_value()) { return write_result{ .failed_ = true }; }
      return write_result{ .accepted_ = offered };
    };
    if constexpr (requires { encode_block(reader, output, options); }) {
      return encode_block(reader, output, options);
    } else {
      return encode(reader, output, options);
    }
  });
}

template<class Options, class Source, class Destination>
auto encode_checked(Source &source, Destination &destination, Options options) -> encode_statistics
{
  auto const encoded = write_stream(source, destination, options);
  if (!client::require_complete(encoded).has_value()) { throw std::logic_error("Expected a complete encoding"); }
  return *encoded.value_if();
}

template<class Options> auto encode_bytes(auto &&plain, Options options = {}) -> std::vector<std::byte>
{
  std::vector<std::byte> archive;
  auto sink = std::back_inserter(archive);
  static_cast<void>(encode_checked(plain, sink, options));
  return archive;
}
}// namespace dacoexec::test
#endif
