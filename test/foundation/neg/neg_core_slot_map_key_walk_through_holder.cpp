// A body of the walk of the keys that reaches the map through an object that
// holds it does not compile: the gate reads each member of each object that
// a body reaches.

#include <foundation/Brand.h>
#include <foundation/core/SlotMap.h>
#include <foundation/effects/Effect.h>

#include <cstdint>

struct HandleTag final {};

struct Table {
    struct[[= ::foundation::brand::arena_member_brand{}]] MapTag final {};
    ::foundation::core::SlotMap<int, HandleTag, MapTag> map =
        ::foundation::core::mint_member_slot_map<int, HandleTag, MapTag>(
            ::foundation::effects::testing::test().alloc,
            ::foundation::core::Quantity<::foundation::core::unit::Element, std::uint32_t>{4});
};

int main() {
    Table table{};
    static_cast<void>(table.map.insert(1).expect("the map has a free slot"));
    table.map.for_each_key([&table](auto const key) noexcept { static_cast<void>(table.map.remove(key)); });
    return static_cast<int>(table.map.size());
}
