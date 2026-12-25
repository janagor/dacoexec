#include "support/host_io.hpp"
#include <array>
#include <catch2/catch_test_macros.hpp>
#include <cstddef>
#include <dacoexec/rle.hpp>
#include <span>

TEST_CASE("A host read error and a partially accepted write stop delivery", "[decoder]")
{
  using namespace dacoexec::test;
  constexpr std::array input{ std::byte{ 7 }, std::byte{ 8 } };
  std::array<std::byte, 2> page{};
  page_source source{ input, true };
  CHECK(source.read(page) == input.size());
  CHECK(page == input);
  CHECK_THROWS_AS(source.read(page), page_source::read_failure);
  for (auto size : { 0U, 1U }) {
    bounded_sink sink{ std::span(page).first(size) };
    CHECK_THROWS_AS(dacoexec::rle::compress_stream(input, sink), bounded_sink::short_write);
    CHECK(sink.accepted_ == size);
    CHECK(sink.calls_ == 1);
    if (size != 0) { CHECK(page.front() == std::byte{ 'D' }); }
  }
}
