// A body of the walk of the values that can store a borrow outside its call
// does not compile: a View of the value would outlive the call, and a remove
// would then end the value under it.

#include <foundation/core/Region.h>
#include <foundation/core/SlotMap.h>
#include <foundation/effects/Effect.h>

#include <cstdint>

struct HandleTag final {};

int main() {
    auto map = ::foundation::core::mint_slot_map<int, HandleTag>(
        ::foundation::effects::testing::test().alloc,
        ::foundation::core::Quantity<::foundation::core::unit::Element, std::uint32_t>{4});
    static_cast<void>(map.insert(1).expect("the map has a free slot"));
    ::foundation::core::View<int const> kept{};
    map.for_each_value([&kept](int const& value) noexcept {
        static_cast<void>(value);
        static_cast<void>(kept.size());
    });
    return static_cast<int>(map.size());
}
