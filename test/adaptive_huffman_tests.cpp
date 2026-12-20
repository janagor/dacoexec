#include <catch2/catch_test_macros.hpp>
#include <cstddef>
#include <dacoexec/detail/adaptive_huffman/tree.hpp>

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
