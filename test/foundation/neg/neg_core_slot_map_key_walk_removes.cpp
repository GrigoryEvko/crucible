// A body of the walk of the keys that removes a value of the map does not
// compile.  A cursor of the keys that a caller read after such a remove gave a
// key of a free slot, and a remove with that key broke the map.  The gate of
// the walk refuses a body that reaches the map.

#include <foundation/core/SlotMap.h>
#include <foundation/effects/Effect.h>

#include <cstdint>

struct HandleTag final {};

int main() {
    auto map = ::foundation::core::mint_slot_map<int, HandleTag>(
        ::foundation::effects::testing::test().alloc,
        ::foundation::core::Quantity<::foundation::core::unit::Element, std::uint32_t>{4});
    static_cast<void>(map.insert(1).expect("the map has a free slot"));
    map.for_each_key([&map](auto const key) noexcept { static_cast<void>(map.remove(key)); });
    return static_cast<int>(map.size());
}
