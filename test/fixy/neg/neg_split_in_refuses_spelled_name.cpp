// A caller who could spell the name of a split could give the shards of
// one split to the rebuild of another split of the same name.  The name sits
// after a pack that absorbs whatever a caller writes, so a second template
// argument lands in the pack and the door refuses the call.

#include <fixy/OwnedRegion.h>
#include <foundation/effects/Effect.h>
#include <foundation/permissions/Permission.h>

#include "../region_arena.h"

#include <cstddef>
#include <utility>

namespace {
struct Buffer {
    using permission_row = ::foundation::effects::Row<>;
};

// An empty class is a well formed brand, so nothing but the pack stops
// this from becoming the name of the split.
struct HeldName {};
}  // namespace

int main() {
    test_owned_region::Arena arena = test_owned_region::region_arena();
    auto region = ::fixy::mint_owned_region<int>(::foundation::effects::testing::test().alloc, arena,
                                                 ::foundation::core::ElementCount{4},
                                                 ::foundation::permissions::mint_permission_root<Buffer>());
    auto whole = ::fixy::split_in<2, HeldName>(std::move(region), [](auto shards) noexcept { return shards; });
    (void)whole;
    return 0;
}
