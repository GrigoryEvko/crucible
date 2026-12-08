// The frame door split_in rebuilds the region only from the shards of its own
// split.  The shards carry the scope brand of the call as the name of their
// split, so a body that gives back the shards of another split gives a Record
// of another type, and the door refuses the body.

#include <fixy/OwnedRegion.h>
#include <foundation/effects/Effect.h>
#include <foundation/permissions/Permission.h>

#include "../owned_region_unchecked_arena.h"

#include <cstddef>
#include <utility>

namespace {
struct Buffer {
    using permission_row = ::foundation::effects::Row<>;
};

auto region_at_one_site(test_owned_region::UncheckedArena& arena) {
    return ::fixy::mint_owned_region<int>(::foundation::effects::testing::test().alloc, arena, std::size_t{4},
                                          ::foundation::permissions::mint_permission_root<Buffer>());
}
}  // namespace

int main() {
    test_owned_region::UncheckedArena arena{};
    auto first = region_at_one_site(arena);
    auto second = region_at_one_site(arena);
    auto parts_second = ::fixy::mint_split<2>(std::move(second));
    auto whole = ::fixy::split_in<2>(std::move(first), [&parts_second](auto shards) noexcept {
        static_cast<void>(shards);
        return std::move(parts_second.shards);
    });
    (void)whole;
    return 0;
}
