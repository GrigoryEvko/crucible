// Negative-compile test.  This file must fail to compile.
//
// A region scope door calls its body with no consume of the captures of the
// body.  A body that holds a linear value by value would end that value with
// no door, after the call.  The linear twin of the door refuses such a body,
// and gives its reason (LinearBody of foundation/core/DoorGates.h).

#include <fixy/OwnedRegion.h>
#include <foundation/core/Array.h>
#include <foundation/effects/Ctx.h>
#include <foundation/permissions/Permission.h>

#include <utility>

namespace {
struct Slots {
    using permission_row = ::foundation::effects::Row<>;
    using scope_door = ::fixy::RegionScopeDoor;
};
struct Kept {
    using permission_row = ::foundation::effects::Row<>;
};
}  // namespace

int main() {
    auto storage = ::foundation::core::mint_heap_array(::foundation::effects::testing::test().alloc,
                                                       ::foundation::core::HeapCount<int>::constant<4>(), 0);
    auto kept = ::foundation::permissions::mint_permission_root<Kept>();
    auto back = ::fixy::with_region<Slots>(std::move(storage),
                                           [held = std::move(kept)](auto region) noexcept { return region; });
    static_cast<void>(back);
    return 0;
}
