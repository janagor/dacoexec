#include "error_test_utils.hpp"
#include <algorithm>
#include <catch2/catch_message.hpp>
#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers.hpp>
#include <cstddef>
#include <dacoexec/deflate.hpp>
#include <dacoexec/detail/deflate/bits.hpp>
#include <dacoexec/detail/deflate/encode.hpp>
#include <dacoexec/detail/io/output_sink.hpp>
#include <dacoexec/error.hpp>
#include <iterator>
#include <span>
#include <vector>

namespace {
namespace impl = dacoexec::detail::deflate;
namespace raw = dacoexec::deflate;
using bytes = std::vector<std::byte>;
using dacoexec::detail::io::iterator_sink;
using dacoexec::errc;
using dacoexec::exception;
using dacoexec::test::error_is;

auto stored(bytes const &plain, std::size_t block_size) -> bytes
{
  bytes result;
  iterator_sink sink(std::back_inserter(result));
  auto const stats = impl::encode(plain, sink, block_size, impl::write_stored<decltype(sink)>);
  CHECK(stats.input_bytes_ == plain.size());
  CHECK(stats.output_bytes_ == result.size());
  CHECK(stats.blocks_ == std::max(std::size_t{ 1 }, (plain.size() + block_size - 1) / block_size));
  CHECK(raw::decompress(result) == plain);
  return result;
}
}// namespace

TEST_CASE("DEFLATE stored writer splits at LEN and marks only the last block", "[deflate]")
{
  constexpr auto limit = impl::max_block_size;
  constexpr std::size_t header = 5;
  CHECK(stored({}, limit) == bytes{ std::byte{ 1 }, std::byte{}, std::byte{}, std::byte{ 255 }, std::byte{ 255 } });
  for (auto size : { limit - 1, limit, limit + 1, limit * 2 }) {
    CAPTURE(size);
    auto const encoded = stored(bytes(size, std::byte{ 0x42 }), limit);
    CHECK(encoded.front() == std::byte{ size <= limit });
    if (size >= limit) {
      CHECK(encoded.at(1) == std::byte{ 255 });
      CHECK(encoded.at(2) == std::byte{ 255 });
      CHECK(encoded.at(3) == std::byte{});
      CHECK(encoded.at(4) == std::byte{});
    }
    if (size > limit) { CHECK(encoded.at(header + limit) == std::byte{ 1 }); }
  }
  bytes result;
  iterator_sink sink(std::back_inserter(result));
  impl::bit_writer output(sink);
  output.write(1, 1);
  impl::write_stored(output, {}, true);
  CHECK(result.front() == std::byte{ 3 });
  CHECK_THROWS_MATCHES(impl::write_stored(output, bytes(limit + 1), true), exception, error_is(errc::invalid_argument));
}
