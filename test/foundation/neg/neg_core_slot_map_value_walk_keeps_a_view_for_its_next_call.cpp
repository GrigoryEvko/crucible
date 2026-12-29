// The body of the walk of the values of a slot map is an rvalue that holds a View by
// value, and its call is not const.  The walk calls it for each value, so a call can
// store a View of its own local in the body, and the next call reads it.  The walk
// refuses it (StoresNoBorrowOutside of foundation/core/CaptureStore.h).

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
    map.for_each_value([kept = ::foundation::core::View<int const>{}](int const& value) mutable noexcept {
        static_cast<void>(value);
        kept = ::foundation::core::View<int const>{};
    });
    return static_cast<int>(map.size());
}
