// Waiting parts start one thread each, so the background capability is
// demanded even when the budget runs no thread, and the contract does not
// change shape with the work.  A foreground context is refused.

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
using FgCtx = eff::Ctx<eff::Test, eff::Row<eff::Effect::Test>>;
}  // namespace

int main() {
    FgCtx ctx{eff::testing::test()};
    test_owned_region::Arena arena = test_owned_region::region_arena();
    auto region = fixy::mint_owned_region<int>(eff::testing::test().alloc, arena, ::fixy::ElementCount{16},
                                               perm::mint_permission_root<RegionWhole>());
    [[maybe_unused]] auto whole = fixy::spawn::mint_parallel_for<2>(
        ctx, fixy::spawn::waiting_parts(), fixy::concurrent::WorkBudget{}, std::move(region), fixy::spawn::reads(),
        [](auto shard, auto) noexcept { (void)shard; });
    return 0;
}
