#include <algorithm>
#include <catch2/catch_test_macros.hpp>
#include <cstddef>
#include <dacoexec/detail/mtf/list.hpp>
#include <iterator>
#include <list>
#include <random>

TEST_CASE("MTF maintains the same permutation as a linked list after each selection", "[mtf]")
{
  dacoexec::detail::mtf::list encoder;
  dacoexec::detail::mtf::list decoder;
  std::list<std::byte> oracle;
  constexpr std::size_t alphabet_size = 256;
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
