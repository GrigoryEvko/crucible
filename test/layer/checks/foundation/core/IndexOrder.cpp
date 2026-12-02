// The compile-time checks of foundation/core/IndexOrder.h.

#include <foundation/core/IndexOrder.h>

#include <cstddef>
#include <type_traits>
#include <utility>

namespace foundation::core {

namespace detail::index_order_checks {

// An insert gives added for a new key and held for a key that the order
// holds, and the keys keep the order of their first inserts, in a constant
// evaluation too.  The first digit is the count, and each later digit is one
// key.
[[nodiscard]] consteval int keeps_the_first_order() noexcept {
    IndexOrder<8> order{};
    bool const is_added = order.insert(index<5>()) == IndexOrderInsert::added;
    static_cast<void>(order.insert(index<2>()));
    bool const is_held = order.insert(index<5>()) == IndexOrderInsert::held;
    static_cast<void>(order.insert(index<7>()));
    int digits = static_cast<int>(order.size());
    for (Index<8> const key : order) {
        digits = digits * 10 + static_cast<int>(key.raw());
    }
    bool const is_member_set = order.contains(index<2>()) && !order.contains(index<3>());
    return is_added && is_held && is_member_set ? digits : -1;
}
static_assert(keeps_the_first_order() == 3527);

// An order of each of the N keys holds N keys, and each later insert gives
// held.
[[nodiscard]] consteval bool holds_each_key_one_time() noexcept {
    IndexOrder<4> order{};
    bool is_each_added = true;
    for (Index<4> const key : IndexRange<4>{}) {
        is_each_added = is_each_added && order.insert(key) == IndexOrderInsert::added;
    }
    bool is_each_held = true;
    for (Index<4> const key : IndexRange<4>{}) {
        is_each_held = is_each_held && order.insert(key) == IndexOrderInsert::held;
    }
    return is_each_added && is_each_held && order.size() == 4;
}
static_assert(holds_each_key_one_time());

static_assert(std::is_same_v<decltype(std::declval<IndexOrder<8> const&>().view()), View<Index<8> const>>);
static_assert(std::is_nothrow_copy_constructible_v<IndexOrder<8>>);

}  // namespace detail::index_order_checks

}  // namespace foundation::core
