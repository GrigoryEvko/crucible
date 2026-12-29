// A body of the frame door with_mut of a region opens the door of the same
// region again.  The two bodies would hold two ViewMuts of one run, and each
// could write it beside the other.  The body reaches the region through a
// capture by a reference that is not const, and the region is linear, so the
// linear twin of the outer door refuses the body (HoldsNoLinearValue of
// foundation/Linear.h) before its store twin.  The twin of a
// named region refuses a door of a named region
// (neg_owned_region_with_mut_of_named).

#include <fixy/OwnedRegion.h>
#include <foundation/effects/Effect.h>
#include <foundation/permissions/Permission.h>

#include "../region_arena.h"

#include <utility>

namespace {
struct RegionWhole {
    using permission_row = ::foundation::effects::Row<>;
};
}  // namespace

int main() {
    test_owned_region::Arena arena = test_owned_region::region_arena();
    auto region = ::fixy::mint_owned_region<int>(::foundation::effects::testing::test().alloc, arena,
                                                 ::foundation::core::ElementCount{0},
                                                 ::foundation::permissions::mint_permission_root<RegionWhole>());
    auto back = ::fixy::with_mut(std::move(region), [&region](auto outer) noexcept {
        auto again = ::fixy::with_mut(std::move(region), [](auto inner) noexcept { static_cast<void>(inner.size()); });
        ::foundation::linear::drop(std::move(again).release());
        static_cast<void>(outer.size());
    });
    ::foundation::linear::drop(std::move(back).release());
    return 0;
}
