// Tests of the ordered set of foundation/core/IndexOrder.h: the order of the
// first inserts, a repeated key, an order of each key, and the invariant that
// the list holds each key of the bit set one time, so size() is the count of
// the keys that contains() finds.

#include <foundation/core/IndexOrder.h>

#include <fixy/Ctx.h>
#include <fixy/check/Check.h>
#include <foundation/effects/Effect.h>

#include <cstddef>

namespace {

// The context of the test, which each check of the Check family takes.
constexpr ::fixy::TestRunnerCtx kTest{::foundation::effects::testing::test()};

using ::foundation::core::Index;
using ::foundation::core::IndexOrder;
using ::foundation::core::IndexOrderInsert;
using ::foundation::core::IndexRange;

// The count of the keys of N positions that the order holds, read through
// contains(): the count of the set bits.  Complexity: O(N).
template <std::size_t N>
[[nodiscard]] std::size_t count_of_held_keys(IndexOrder<N> const& order) noexcept {
    std::size_t count = 0;
    for (Index<N> const key : IndexRange<N>{}) {
        if (order.contains(key)) ++count;
    }
    return count;
}

// The keys of the order in the order of their first inserts, as digits.
template <std::size_t N>
[[nodiscard]] std::size_t digits_of(IndexOrder<N> const& order) noexcept {
    std::size_t digits = 0;
    for (Index<N> const key : order) {
        digits = digits * 10 + key.raw();
    }
    return digits;
}

// A new key goes after the last key, and a repeated key gives held and keeps
// its first place.  The count of the list stays the count of the set bits.
void test_order_of_the_first_inserts() {
    IndexOrder<10> order{};
    CRUCIBLE_TEST_ASSERT(kTest, order.size() == 0 && count_of_held_keys(order) == 0);
    CRUCIBLE_TEST_ASSERT(kTest, order.insert(::foundation::core::index<4>()) == IndexOrderInsert::added);
    CRUCIBLE_TEST_ASSERT(kTest, order.insert(::foundation::core::index<9>()) == IndexOrderInsert::added);
    CRUCIBLE_TEST_ASSERT(kTest, order.insert(::foundation::core::index<1>()) == IndexOrderInsert::added);
    CRUCIBLE_TEST_ASSERT(kTest, order.insert(::foundation::core::index<9>()) == IndexOrderInsert::held);
    CRUCIBLE_TEST_ASSERT(kTest, order.size() == 3 && count_of_held_keys(order) == 3);
    CRUCIBLE_TEST_ASSERT(kTest, digits_of(order) == 491);
    CRUCIBLE_TEST_ASSERT(kTest, order.contains(::foundation::core::index<1>()));
    CRUCIBLE_TEST_ASSERT(kTest, !order.contains(::foundation::core::index<0>()));
    CRUCIBLE_TEST_ASSERT(kTest, order.view().size() == 3);
}

// An order of each of the N keys, inserted with a stride that visits each key
// one time, holds N keys in the order of the stride.  After N inserts each
// insert gives held, the count stays N, and the count of the list stays the
// count of the set bits.
void test_order_of_each_key() {
    constexpr std::size_t count = 97;
    constexpr std::size_t stride = 13;
    IndexOrder<count> order{};
    std::size_t position = 0;
    for (std::size_t turn = 0; turn < count; ++turn) {
        Index<count> const key = Index<count>::check(position).expect("the stride stays below the count");
        CRUCIBLE_TEST_ASSERT(kTest, order.insert(key) == IndexOrderInsert::added);
        CRUCIBLE_TEST_ASSERT(kTest, order.size() == turn + 1 && count_of_held_keys(order) == turn + 1);
        position = (position + stride) % count;
    }
    std::size_t expected = 0;
    bool is_in_order = true;
    for (Index<count> const key : order) {
        is_in_order = is_in_order && key.raw() == expected;
        expected = (expected + stride) % count;
    }
    CRUCIBLE_TEST_ASSERT(kTest, is_in_order);
    for (Index<count> const key : IndexRange<count>{}) {
        CRUCIBLE_TEST_ASSERT(kTest, order.insert(key) == IndexOrderInsert::held);
    }
    CRUCIBLE_TEST_ASSERT(kTest, order.size() == count && count_of_held_keys(order) == count);
}

}  // namespace

int main() {
    test_order_of_the_first_inserts();
    test_order_of_each_key();
    ::fixy::check::pass(kTest, "test_core_index_order: all tests passed\n");
    return 0;
}
