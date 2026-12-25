#include <array>
#include <catch2/catch_test_macros.hpp>
#include <cstddef>
#include <cstdint>
#include <dacoexec/detail/huffman/canonical_impl.hpp>
#include <dacoexec/detail/huffman/input_table.hpp>
#include <dacoexec/detail/huffman/types.hpp>
#include <dacoexec/errc.hpp>
#include <dacoexec/result.hpp>
#include <limits>
#include <span>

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

TEST_CASE("DHF1 prefix traversal resumes across the full width and checks unused low bits", "[dhf1]")
{
  dhf::input_table tree;
  dhf::code_length_table widths{};
  for (std::size_t index = 0; index != 32; ++index) { widths.at(index) = static_cast<std::uint8_t>(index + 1); }
  widths.back() = 32;
  REQUIRE(tree.build(widths, 168).has_value());
  std::array<std::byte, 2> output{};
  std::span<std::byte> remaining(output);
  // 0 is symbol zero. The following 32 one bits form symbol 255.
  REQUIRE(tree.expand(std::byte{ 127 }, 0, remaining).has_value());
  for (std::uint64_t index = 1; index < 4; ++index) {
    REQUIRE(tree.expand(std::byte{ 255 }, index * 8U, remaining).has_value());
    CHECK(remaining.size() == 1);
  }
  REQUIRE(tree.expand(std::byte{ 128 }, 32, remaining).has_value());
  CHECK(remaining.empty());
  CHECK(output.front() == std::byte{ 0 });
  CHECK(output.back() == std::byte{ 255 });
  auto const extra = tree.expand(std::byte{ 0 }, 40, remaining);
  REQUIRE(extra.error_if());
  CHECK(*extra.error_if() == dacoexec::failure{ dacoexec::errc::invalid_payload, dacoexec::field::padding, 40 });

  widths = {};
  widths.at(65) = 1;
  for (unsigned value = 0; value < 256; ++value) {
    REQUIRE(tree.build(widths, 168).has_value());
    remaining = output;
    auto const status = tree.expand(static_cast<std::byte>(value), 2216, remaining);
    if (value == 0) {
      REQUIRE(status.has_value());
      CHECK(output.front() == std::byte{ 'A' });
      CHECK(output.back() == std::byte{ 'A' });
    } else {
      REQUIRE(status.error_if());
      auto first = (value & 64U) != 0 ? 1U : 2U;
      if ((value & 128U) != 0) { first = 0; }
      CHECK(status.error_if()->bit_offset_ == 2216 + first);
      CHECK(status.error_if()->field_ == (first == 2 ? dacoexec::field::padding : dacoexec::field::body));
    }
  }
  widths.fill(8);
  REQUIRE(tree.build(widths, 168).has_value());
  for (unsigned value = 0; value < 256; ++value) {
    remaining = output;
    REQUIRE(tree.expand(static_cast<std::byte>(value), 2216, remaining).has_value());
    CHECK(output.front() == static_cast<std::byte>(value));
    CHECK(remaining.size() == 1);
  }
}

// NOLINTEND(cppcoreguidelines-avoid-magic-numbers,readability-magic-numbers)
