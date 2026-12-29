// Negative compile test.  This file must fail to compile.
//
// With more than one shard, each shard calls its own copy of the body, so the
// body must copy.  The body here only moves.  So the call binds to the deleted
// twin of the loop (UncopiedBody of fixy/concurrent/Spawn.h).
//
// Expected diagnostic: the deleted twin of mint_parallel_for with its reason.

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

struct MoveOnlyBody {
    MoveOnlyBody() = default;
    MoveOnlyBody(MoveOnlyBody const&) = delete("a body that owns a resource is not copied");
    MoveOnlyBody(MoveOnlyBody&&) noexcept = default;
    template <class Shard, class Place>
    void operator()(Shard shard, Place) noexcept {
        (void)shard;
    }
};
}  // namespace

int main() {
    BgCtx ctx{eff::testing::bg()};
    test_owned_region::Arena arena = test_owned_region::region_arena();
    auto region = fixy::mint_owned_region<int>(eff::testing::test().alloc, arena, ::fixy::ElementCount{16},
                                               perm::mint_permission_root<RegionWhole>());
    [[maybe_unused]] auto whole =
        fixy::spawn::mint_parallel_for<2>(ctx, fixy::spawn::waiting_parts(), fixy::concurrent::WorkBudget{},
                                          std::move(region), fixy::spawn::reads(), MoveOnlyBody{});
    return 0;
}
