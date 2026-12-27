// The value walk of a slot map lends no value that can keep a borrow of a local
// of the body.
//
// Violation: the value holds a View.  The body writes a View of its own array
// through a second name of the value, and the map keeps the value.
//
// Expected diagnostic: the store twin of the walk gives the reason.

#include <foundation/core/Array.h>
#include <foundation/core/Quantity.h>
#include <foundation/core/Region.h>
#include <foundation/core/SlotMap.h>
#include <foundation/effects/Effect.h>

#include <cstdint>

namespace {
struct Holder {
    ::foundation::core::View<int const> note{};
};
struct HolderTag final {};
}  // namespace

int main() {
    auto map = ::foundation::core::mint_slot_map<Holder, HolderTag>(
        ::foundation::effects::testing::test().alloc,
        ::foundation::core::Quantity<::foundation::core::unit::Element, std::uint32_t>{2});
    static_cast<void>(map.insert(Holder{}));
    map.for_each_value([](Holder& held) noexcept {
        ::foundation::core::FixedArray<int, 4> const local{7, 7, 7, 7};
        Holder& second = held;
        second.note = local.view();
    });
    return static_cast<int>(map.size());
}
