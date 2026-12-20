#include "error_test_utils.hpp"
#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers.hpp>
#include <cstddef>
#include <dacoexec/detail/adaptive_huffman/payload.hpp>
#include <dacoexec/detail/adaptive_huffman/tree.hpp>
#include <iterator>
#include <ranges>
#include <vector>

namespace {
using dacoexec::detail::adaptive_huffman::tree;

auto valid_tree(tree const &model, unsigned count) -> bool
{
  if (model.at(tree::root).weight_ != count || model.at(tree::root).parent_ != tree::none
      || model.at(model.nyt()).weight_ != 0) {
    return false;
  }
  for (auto number = model.nyt(); number <= tree::root; ++number) {
    auto const &entry = model.at(number);
    if (number != tree::root) {
      if (entry.parent_ <= number || entry.weight_ > model.at(number + 1).weight_) { return false; }
      auto const &parent = model.at(entry.parent_);
      if ((number % 2 == 0 ? parent.left_ : parent.right_) != number) { return false; }
    }
    if (entry.leaf()) {
      if (number != model.nyt()
          && (entry.symbol_ >= tree::alphabet || model.find(static_cast<std::byte>(entry.symbol_)) != number)) {
        return false;
      }
    } else if (entry.left_ + 1 != entry.right_
               || entry.weight_ != model.at(entry.left_).weight_ + model.at(entry.right_).weight_) {
      return false;
    }
  }
  return true;
}

auto extend(tree const &model, unsigned length) -> void
{
  constexpr unsigned max_length = 7;
  if (length == max_length) { return; }
  for (unsigned value = 0; value < 4; ++value) {
    auto next = model;
    next.observe(static_cast<std::byte>(value));
    REQUIRE(valid_tree(next, length + 1));
    extend(next, length + 1);
  }
}
}// namespace

TEST_CASE("FGK keeps ordered siblings, symbol indexes and subtree weights after each update", "[adaptive-huffman]")
{
  tree model;
  REQUIRE(valid_tree(model, 0));
  extend(model, 0);
  for (unsigned value = 0; value < tree::alphabet * 2; ++value) {
    model.observe(static_cast<std::byte>(value % tree::alphabet));
    REQUIRE(valid_tree(model, value + 1));
  }
  CHECK(model.nyt() == 0);
}

namespace {
using bytes = std::vector<std::byte>;
namespace fgk = dacoexec::detail::adaptive_huffman;
constexpr std::byte letter{ 'A' };
constexpr std::byte zero{};
}// namespace

// Wire bytes from the DAH1 bit layout.
// NOLINTBEGIN(cppcoreguidelines-avoid-magic-numbers,readability-magic-numbers)
TEST_CASE("DAH1 packs pre-update paths MSB first and rejects invalid padding and NYT literals", "[adaptive-huffman]")
{
  bytes const run(6, letter);
  CHECK(fgk::encode_payload(run) == bytes{ letter, std::byte{ 0xf8 } });
  CHECK(fgk::decode_payload(fgk::encode_payload(run), run.size()) == run);
  auto const reject = [](bytes const &body, std::size_t count) -> void {
    CHECK_THROWS_MATCHES(
      fgk::decode_payload(body, count), dacoexec::exception, dacoexec::test::error_is(dacoexec::errc::invalid_payload));
  };
  reject({ letter, std::byte{ 0xf9 } }, 6);
  reject({ letter, std::byte{ 0xf8 }, zero }, 6);
  reject({ letter }, 2);
  reject({ letter, zero }, 2);
  reject({ letter, std::byte{ 0x20 }, std::byte{ 0x80 } }, 2);
  // A, NYT B, six more A bits, then just the first edge towards B.
  reject({ letter, std::byte{ 0x21 }, std::byte{ 0x7e } }, 9);
}

// NOLINTEND(cppcoreguidelines-avoid-magic-numbers,readability-magic-numbers)

TEST_CASE("FGK handles all byte values and closes NYT when the alphabet is exhausted", "[adaptive-huffman]")
{
  tree model;
  bytes plain;
  bytes packed;
  dacoexec::bit_writer writer(std::back_inserter(packed));
  for (unsigned i = 0; i < tree::alphabet; ++i) {
    plain.push_back(static_cast<std::byte>(i));
    fgk::write_symbol(model, plain.back(), writer);
  }
  static_cast<void>(writer.finish());
  CHECK(fgk::decode_payload(packed, plain.size()) == plain);
  // Feed the exhausted tree's actual NYT path without updating it.
  bytes invalid;
  dacoexec::bit_writer path(std::back_inserter(invalid));
  std::vector<bool> reversed;
  for (auto number = model.nyt(); number != tree::root; number = model.at(number).parent_) {
    reversed.push_back(model.at(model.at(number).parent_).right_ == number);
  }
  for (auto bit : reversed | std::views::reverse) { path.write_bit(bit); }
  path.write_bits({ .value_ = 0, .bit_count_ = fgk::literal_bits });
  static_cast<void>(path.finish());
  dacoexec::bit_reader reader(invalid, invalid.size() * fgk::literal_bits);
  CHECK_THROWS_MATCHES(
    fgk::read_symbol(model, reader), dacoexec::exception, dacoexec::test::error_is(dacoexec::errc::invalid_payload));
  CHECK(reader.remaining_bits() >= fgk::literal_bits);
}
