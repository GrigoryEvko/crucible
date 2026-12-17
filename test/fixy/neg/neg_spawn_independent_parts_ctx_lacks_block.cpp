// Negative compile test.  This file must fail to compile.
//
// Independent parts run on the workers of a host, and the caller parks on
// the latches of the joins of the pool, so the context of the loop must own
// Block (CtxVisitsPool of fixy/concurrent/WorkerPool.h).  A background
// context that owns Bg and no Block is refused, and the refusal names the
// gate of a visitor of the pool.

#include <fixy/concurrent/PoolHost.h>
#include <fixy/concurrent/Spawn.h>
#include <foundation/permissions/Permission.h>

#include "../owned_region_unchecked_arena.h"

#include <utility>

namespace eff = foundation::effects;
namespace perm = foundation::permissions;

namespace {
struct RegionWhole {
    using permission_row = ::foundation::effects::Row<>;
};
using HostCtx =
    eff::Ctx<eff::Bg,
             eff::Row<eff::Effect::Bg, eff::Effect::Alloc, eff::Effect::IO, eff::Effect::Block, eff::Effect::Nondet>>;
using BgCtx = eff::Ctx<eff::Bg, eff::Row<eff::Effect::Bg>>;
}  // namespace

int main() {
    ::fixy::FixedArray<fixy::concurrent::WorkerPlace, 1> const places{};
    ::fixy::Box<fixy::concurrent::PoolHost<1, 1>> const host =
        fixy::concurrent::mint_pool_host<1, 1>(HostCtx{eff::testing::bg()}, fixy::thread::ThreadOptions{},
                                               places.view())
            .expect("a host of one seat");
    const BgCtx ctx{eff::testing::bg()};
    test_owned_region::UncheckedArena arena{};
    auto region = fixy::mint_owned_region<int>(eff::testing::test().alloc, arena, ::fixy::ElementCount{0},
                                               perm::mint_permission_root<RegionWhole>());
    [[maybe_unused]] auto whole = fixy::spawn::mint_parallel_for<2>(
        ctx, fixy::spawn::independent_parts(*host), fixy::concurrent::WorkBudget{}, std::move(region),
        fixy::spawn::reads(), [](auto shard, auto) noexcept { (void)shard; });
    return 0;
}
