// A body of the walk of the values that inserts into the map does not
// compile: the gate of the walk refuses a body that reaches the map, before
// the gate of a stored borrow.

#include <foundation/core/SlotMap.h>
#include <foundation/effects/Effect.h>

#include <cstdint>

struct HandleTag final {};

int main() {
    auto map = ::foundation::core::mint_slot_map<int, HandleTag>(
        ::foundation::effects::testing::test().alloc,
        ::foundation::core::Quantity<::foundation::core::unit::Element, std::uint32_t>{4});
    static_cast<void>(map.insert(1).expect("the map has a free slot"));
    map.for_each_value([&map](int const value) noexcept { static_cast<void>(map.insert(value)); });
    return static_cast<int>(map.size());
}
