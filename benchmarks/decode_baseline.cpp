// Standalone release measurement. See docs/strict-decoding.md.
#include "../src/decoder_driver.hpp"
#include "../test/support/host_io.hpp"
#include "../test/support/peak_allocations.hpp"
#include <algorithm>
#include <array>
#include <chrono>
#include <cstddef>
#include <cstdlib>
#include <dacoexec/deflate.hpp>
#include <dacoexec/gzip.hpp>
#include <dacoexec/rle.hpp>
#include <dacoexec/zlib.hpp>
#include <iostream>
#include <span>
#include <vector>

namespace {
using bytes = std::vector<std::byte>;
using dacoexec::test::bounded_sink;

void measure(char const *name, bytes const &plain, bytes wire, auto decode)
{
  bytes output(plain.size());
  for (bool damaged : { false, true }) {
    if (damaged) { wire.pop_back(); }
    constexpr std::size_t iterations = 32;
    std::array<double, 5> times{};
    std::size_t attempts = 0;
    for (auto &time : times) {
      dacoexec::test::peak_allocations counter;
      auto const start = std::chrono::steady_clock::now();
      for (std::size_t i = 0; i < iterations; ++i) {
        bounded_sink sink{ output };
        if (decode(wire, sink) == damaged || (!damaged && sink.accepted_ != plain.size())) { std::abort(); }
      }
      time = std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count();
      attempts = counter.attempts() / iterations;
      if (!damaged && output != plain) { std::abort(); }
    }
    std::ranges::sort(times);
    std::cout << name << (damaged ? " truncated " : " valid ") << iterations / times.at(2)
              << " MiB/s, allocations per decode " << attempts << '\n';
  }
}

template<class Decoder> auto read_stream(bytes &wire, bounded_sink &sink) -> bool
{
  Decoder decoder;
  if (!decoder.reset({ .max_output_bytes_ = sink.storage_.size() }).has_value()) { std::abort(); }
  dacoexec::client::range_reader pages(wire);
  return dacoexec::client::drive(decoder, pages, sink).has_value() && decoder.progress().complete_;
}

auto native(auto decode)
{
  return [decode](bytes &wire, bounded_sink &sink) {
    try {
      static_cast<void>(decode(wire, sink, {}));
      return true;
    } catch (dacoexec::exception const &) {
      return false;
    }
  };
}
}// namespace

int main()
{
  using namespace dacoexec;
  bytes plain(1U << 20U);
  for (std::size_t i = 0; i < plain.size(); ++i) { plain.at(i) = static_cast<std::byte>((i / 32U) % 251U); }
  bytes scratch(plain.size());
  measure("rle", plain, rle::compress(plain), [&](bytes &wire, bounded_sink &sink) {
    rle::decoder decoder;
    if (!decoder.reset({ scratch.size(), plain.size() }, scratch).has_value()) { std::abort(); }
    client::range_reader pages(wire);
    return client::drive(decoder, pages, sink).has_value() && decoder.progress().complete_;
  });
  measure("deflate", plain, deflate::compress(plain), read_stream<deflate::decoder>);
  measure("zlib", plain, zlib::compress(plain), native(zlib::decompress_stream<bytes &, bounded_sink &>));
  measure("gzip", plain, gzip::compress(plain), native(gzip::decompress_stream<bytes &, bounded_sink &>));
}
