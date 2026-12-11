// Negative compile test.  This file must fail to compile.
//
// Each worker of a parallel loop calls the body for each of its shards with
// no consume, so a token that the body holds by value would end with the
// body after the loop, where no rule reads it.  The loop here has one shard,
// so no copy of the body refuses it first.  The linear twin of the door
// refuses the body with its reason at the call (LinearBody of
// foundation/core/DoorGates.h).

#include <fixy/concurrent/Spawn.h>
#include <foundation/permissions/Permission.h>

#include "../owned_region_unchecked_arena.h"

#include <cstddef>
#include <utility>

namespace eff = foundation::effects;
namespace perm = foundation::permissions;

namespace {
struct RegionWhole {
    using permission_row = ::foundation::effects::Row<>;
};
struct Spent {
    using permission_row = ::foundation::effects::Row<>;
};
using BgCtx = eff::Ctx<eff::Bg, eff::Row<eff::Effect::Bg, eff::Effect::Alloc>>;
}  // namespace

int main() {
    BgCtx ctx{eff::testing::bg()};
    test_owned_region::UncheckedArena arena{};
    auto region = fixy::mint_owned_region<int>(eff::testing::test().alloc, arena, ::fixy::ElementCount{16},
                                               perm::mint_permission_root<RegionWhole>());
    auto spent = perm::mint_permission_root<Spent>();
    [[maybe_unused]] auto whole = fixy::spawn::mint_parallel_for<fixy::spawn::BodyCoupling::Independent, 1>(
        ctx, fixy::concurrent::WorkBudget{}, std::move(region), fixy::spawn::reads(),
        [held = std::move(spent)](auto shard, auto) noexcept { static_cast<void>(shard); });
    return 0;
}
