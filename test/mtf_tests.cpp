#include <algorithm>
#include <catch2/catch_test_macros.hpp>
#include <cstddef>
#include <dacoexec/detail/mtf/block.hpp>
#include <dacoexec/detail/mtf/list.hpp>
#include <dacoexec/mtf.hpp>
#include <dacoexec/result.hpp>
#include <iterator>
#include <list>
#include <random>
#include <span>
#include <vector>

namespace {
using std::byte;
using bytes = std::vector<byte>;
constexpr std::size_t alphabet_size = 256;
constexpr byte last_rank{ 255 };
}// namespace

TEST_CASE("MTF maintains the same permutation as a linked list after each selection", "[mtf]")
{
  dacoexec::detail::mtf::list encoder;
  dacoexec::detail::mtf::list decoder;
  std::list<std::byte> oracle;
  for (std::size_t i = 0; i < alphabet_size; ++i) { oracle.push_back(static_cast<std::byte>(i)); }

  auto const select = [&](std::byte rank) -> void {
    auto const selected = std::next(oracle.begin(), std::to_integer<std::ptrdiff_t>(rank));
    REQUIRE(encoder.encode(*selected) == rank);
    REQUIRE(decoder.decode(rank) == *selected);
    oracle.splice(oracle.begin(), oracle, selected);
    REQUIRE(std::ranges::equal(encoder.symbols(), oracle));
    REQUIRE(std::ranges::equal(decoder.symbols(), oracle));
  };
  for (std::size_t i = 0; i < alphabet_size; ++i) { select(static_cast<std::byte>(i)); }
  std::minstd_rand next;
  constexpr std::size_t selections = 1024;
  for (std::size_t i = 0; i < selections; ++i) { select(static_cast<std::byte>(next())); }
}

TEST_CASE("MTF resets to ascending byte order for each block", "[mtf]")
{
  CHECK(dacoexec::mtf::encode({}).empty());
  CHECK(dacoexec::mtf::decode({}).empty());
  bytes const input{ byte{ 2 }, byte{ 2 }, byte{ 1 }, byte{ 2 } };
  bytes const ranks{ byte{ 2 }, byte{ 0 }, byte{ 2 }, byte{ 1 } };
  CHECK(dacoexec::mtf::encode(input) == ranks);
  CHECK(dacoexec::mtf::encode(input) == ranks);
  CHECK(dacoexec::mtf::decode(ranks) == input);
  CHECK(dacoexec::mtf::decode(ranks) == input);
}

TEST_CASE("MTF handles every rank and repeated selections at both ends", "[mtf]")
{
  bytes alphabet;
  for (std::size_t i = 0; i < alphabet_size; ++i) { alphabet.push_back(static_cast<byte>(i)); }
  CHECK(dacoexec::mtf::encode(alphabet) == alphabet);
  CHECK(dacoexec::mtf::decode(alphabet) == alphabet);

  bytes const repeated(alphabet_size, last_rank);
  bytes front(alphabet_size, byte{ 0 });
  front.front() = last_rank;
  CHECK(dacoexec::mtf::encode(repeated) == front);
  CHECK(dacoexec::mtf::decode(front) == repeated);

  std::ranges::reverse(alphabet);
  CHECK(dacoexec::mtf::encode(alphabet) == repeated);
  CHECK(dacoexec::mtf::decode(repeated) == alphabet);
}

TEST_CASE("MTF preflights output and permits decoding in place", "[mtf]")
{
  namespace impl = dacoexec::detail::mtf;
  bytes ranks{ byte{ 2 }, byte{}, byte{ 2 }, byte{ 1 } };
  bytes const copy = ranks;
  auto const short_buffer = impl::map_block<&impl::list::decode>(ranks, std::span(ranks).first(3));
  REQUIRE(short_buffer.error_if());
  CHECK(*short_buffer.error_if() == dacoexec::failure{ dacoexec::errc::capacity_exceeded, dacoexec::field::output });
  CHECK(ranks == copy);
  REQUIRE(impl::map_block<&impl::list::decode>(ranks, ranks).has_value());
  CHECK(ranks == dacoexec::mtf::decode(copy));
}
