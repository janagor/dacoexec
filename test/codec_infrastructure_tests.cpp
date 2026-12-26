#include <catch2/catch_test_macros.hpp>
#include <dacoexec/detail/adt/static_priority_queue.hpp>

namespace {
// A stateful ordering verifies that the reusable heap honors its comparator.
struct order
{
  bool minimum_first_ = false;

  constexpr auto operator()(int lhs, int rhs) const -> bool { return minimum_first_ ? lhs > rhs : lhs < rhs; }
};

constexpr auto constexpr_heap_ordering() -> bool
{
  dacoexec::detail::adt::static_priority_queue<int, 3, order> queue{ order{ true } };
  if (!queue.push(3) || !queue.push(1) || !queue.push(2)) { return false; }
  return queue.pop() == 1 && queue.pop() == 2 && queue.pop() == 3 && queue.empty();
}

static_assert(constexpr_heap_ordering());

}// namespace

TEST_CASE("static priority queues retain ordering and contents at capacity", "[adt][codec]")
{
  dacoexec::detail::adt::static_priority_queue<int, 2, order> queue{ order{ false } };
  REQUIRE(queue.push(1));
  REQUIRE(queue.push(2));
  REQUIRE_FALSE(queue.push(3));
  REQUIRE(queue.size() == 2);
  REQUIRE(queue.pop() == 2);
  REQUIRE(queue.push(3));
  REQUIRE(queue.pop() == 3);
  REQUIRE(queue.pop() == 1);
  REQUIRE_FALSE(queue.pop());

  dacoexec::detail::adt::static_priority_queue<int, 0> empty;
  REQUIRE_FALSE(empty.push(1));
  REQUIRE_FALSE(empty.pop());
  REQUIRE(empty.empty());
}
