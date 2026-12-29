// The value walk of a slot map lends no value that can keep a borrow of a local
// of the body.
//
// Violation: the value holds a View, and the map keeps the value.  The body could
// leave a View of its own array there.  The walk reads only the types, so this
// body writes nothing.
//
// Expected diagnostic: the store twin of the walk gives the reason.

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
    map.for_each_value([](Holder&) noexcept {});
    return static_cast<int>(map.size());
}
