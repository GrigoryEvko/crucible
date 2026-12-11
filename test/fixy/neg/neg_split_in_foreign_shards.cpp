// The frame door split_in rebuilds the region only from the shards of its own
// split.  The shards carry the scope brand of the call as the name of their
// split, so a body that gives back the shards of another split gives a Record
// of another type, and the door refuses the body.  Here the inner split gives
// back the shards of the outer split.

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
    return ::fixy::mint_owned_region<int>(::foundation::effects::testing::test().alloc, arena,
                                          ::foundation::core::ElementCount{4},
                                          ::foundation::permissions::mint_permission_root<Buffer>());
}
}  // namespace

int main() {
    test_owned_region::UncheckedArena arena{};
    auto first = region_at_one_site(arena);
    auto second = region_at_one_site(arena);
    // The outer body states its result, so only the inner door refuses.
    auto whole = ::fixy::split_in<2>(std::move(first), [&second](auto outer) noexcept -> decltype(outer) {
        auto inner_whole = ::fixy::split_in<2>(std::move(second), [&outer](auto inner) noexcept {
            static_cast<void>(inner);
            return std::move(outer);
        });
        static_cast<void>(inner_whole);
        return outer;
    });
    (void)whole;
    return 0;
}
