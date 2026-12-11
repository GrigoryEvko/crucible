// A brand names a mint site, not a mint call, so two regions minted at one
// site are one type.  The frame door split_in names each split with the scope
// brand of its call, so the shards of two splits at one site in one helper are
// two types too.  A body of the split of the first region that gives back the
// shards of the split of the second region gives a Record of another type, and
// the door refuses the body.  So the rebuild cannot take shard 0 of one region
// and shard 1 of another.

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

// The one split site of the fixture.
template <class Region, class Body>
auto split_at_one_site(Region region, Body body) {
    return ::fixy::split_in<2>(std::move(region), std::move(body));
}
}  // namespace

int main() {
    test_owned_region::UncheckedArena arena{};
    auto first = region_at_one_site(arena);
    auto second = region_at_one_site(arena);
    static_assert(std::is_same_v<decltype(first), decltype(second)>, "one mint site is one type");
    // The body of the first split states its result, so only the door of the
    // second split refuses.
    auto whole = split_at_one_site(std::move(first), [&second](auto first_shards) noexcept -> decltype(first_shards) {
        auto second_whole = split_at_one_site(std::move(second), [&first_shards](auto second_shards) noexcept {
            static_cast<void>(second_shards);
            return std::move(first_shards);
        });
        static_cast<void>(second_whole);
        return first_shards;
    });
    (void)whole;
    return 0;
}
