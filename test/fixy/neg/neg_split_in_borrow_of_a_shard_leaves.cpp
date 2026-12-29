// The frame door split_in ends the shards of its split when the body returns,
// so a value that the body gives beside the shards holds no borrow, which can
// name a shard.  The door refuses each such body, also one whose borrow names
// an object outside the split.

#include <fixy/OwnedRegion.h>
#include <foundation/core/Array.h>
#include <foundation/core/Record.h>
#include <foundation/effects/Effect.h>
#include <foundation/permissions/Permission.h>

#include "../region_arena.h"

#include <cstddef>
#include <utility>

namespace {
struct Buffer {
    using permission_row = ::foundation::effects::Row<>;
};
}  // namespace

int main() {
    test_owned_region::Arena arena = test_owned_region::region_arena();
    ::foundation::core::FixedArray<int, 1> const outside{7};
    auto region = ::fixy::mint_owned_region<int>(::foundation::effects::testing::test().alloc, arena,
                                                 ::foundation::core::ElementCount{4},
                                                 ::foundation::permissions::mint_permission_root<Buffer>());
    auto kept = ::fixy::split_in<2>(std::move(region), [&outside](auto shards) noexcept {
        return ::foundation::core::Record<::foundation::core::View<int const, 1>, decltype(shards)>{outside.view(),
                                                                                                    std::move(shards)};
    });
    (void)kept;
    return 0;
}
