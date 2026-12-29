// mint_parallel_for takes the parts of its shards after the context, with no
// default: independent parts on a host, or waiting parts.  Its count of
// workers changes with the budget and with the caches of the host, and two
// shards that wait on each other never end on one thread.  So a loop that
// does not state whether its shards wait on each other is refused: the call
// with no parts misses an argument of the door.

#include <fixy/concurrent/Spawn.h>
#include <foundation/permissions/Permission.h>

#include "../region_arena.h"

#include <cstddef>
#include <utility>

namespace eff = foundation::effects;
namespace perm = foundation::permissions;

namespace {
struct RegionWhole {
    using permission_row = ::foundation::effects::Row<>;
};
using BgCtx = eff::Ctx<eff::Bg, eff::Row<eff::Effect::Bg, eff::Effect::Alloc>>;
}  // namespace

// The call is refused at its template arguments, so the region holds no
// element and the fixture runs nothing.
int main() {
    BgCtx ctx{eff::testing::bg()};
    test_owned_region::Arena arena = test_owned_region::region_arena();
    auto region = fixy::mint_owned_region<int>(eff::testing::test().alloc, arena, ::fixy::ElementCount{0},
                                               perm::mint_permission_root<RegionWhole>());
    [[maybe_unused]] auto whole =
        fixy::spawn::mint_parallel_for<2>(ctx, fixy::concurrent::WorkBudget{}, std::move(region), fixy::spawn::reads(),
                                          [](auto shard, auto) noexcept { (void)shard; });
    return 0;
}
