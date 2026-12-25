#include <array>
#include <catch2/catch_test_macros.hpp>
#include <cstddef>
#include <cstdint>
#include <dacoexec/detail/huffman/canonical_impl.hpp>
#include <dacoexec/detail/huffman/types.hpp>
#include <dacoexec/errc.hpp>
#include <dacoexec/result.hpp>
#include <limits>

namespace {
namespace dhf = dacoexec::detail::huffman;
}

// NOLINTBEGIN(cppcoreguidelines-avoid-magic-numbers,readability-magic-numbers)
TEST_CASE("DHF1 canonical words match hand-assigned MSB codes and reject malformed trees", "[dhf1]")
{
  dhf::canonical_words words{};
  dhf::code_length_table widths{};
  auto invalid = [&]() -> void {
    auto const previous = words;
    auto const status = dhf::checked_words(widths, words, 168);
    REQUIRE(status.error_if());
    CHECK(*status.error_if() == dacoexec::failure{ dacoexec::errc::invalid_frame, dacoexec::field::literal_tree, 168 });
    CHECK(words == previous);
  };
  invalid();
  widths.back() = 1;
  REQUIRE(dhf::checked_words(widths, words, 168).has_value());
  CHECK(words.back() == dhf::codeword{ .bits_ = 0, .length_ = 1 });
  widths.back() = 2;
  invalid();
  widths.front() = 3;
  invalid();
  widths = { 3, 1, 3, 2 };
  REQUIRE(dhf::checked_words(widths, words, 168).has_value());
  CHECK(words.at(0) == dhf::codeword{ .bits_ = 6, .length_ = 3 });
  CHECK(words.at(1) == dhf::codeword{ .bits_ = 0, .length_ = 1 });
  CHECK(words.at(2) == dhf::codeword{ .bits_ = 7, .length_ = 3 });
  CHECK(words.at(3) == dhf::codeword{ .bits_ = 2, .length_ = 2 });
  widths.back() = 1;
  invalid();
  widths.back() = 33;
  invalid();
  widths = {};
  for (std::size_t index = 0; index != 32; ++index) { widths.at(index) = static_cast<std::uint8_t>(index + 1); }
  widths.back() = 32;
  REQUIRE(dhf::checked_words(widths, words, 168).has_value());
  CHECK(words.back().bits_ == std::numeric_limits<std::uint32_t>::max());
  widths.fill(8);
  REQUIRE(dhf::checked_words(widths, words, 168).has_value());
  for (std::size_t index = 0; index != words.size(); ++index) { CHECK(words.at(index).bits_ == index); }
}

// NOLINTEND(cppcoreguidelines-avoid-magic-numbers,readability-magic-numbers)
