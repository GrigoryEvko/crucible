// Negative compile test.  This file must fail to compile.
//
// The body of mint_parallel_for_n owns a HeapArray by value, which does not copy,
// and the loop calls copies of its body.  So the deleted twin of the loop refuses
// the body with that reason (UncopiedBody of fixy/concurrent/Spawn.h).

#include <fixy/concurrent/Spawn.h>

#include "../region_arena.h"
#include "../stored_borrow_rig.h"

namespace rig = stored_borrow_rig;

int main() {
    rig::LoopCtx const ctx{rig::eff::testing::bg()};
    test_owned_region::Arena arena = test_owned_region::region_arena();
    auto region = ::fixy::mint_owned_region<int>(rig::eff::testing::test().alloc, arena, ::fixy::ElementCount{16},
                                                 ::foundation::permissions::mint_permission_root<rig::Written>());
    ::fixy::spawn::mint_parallel_for_n(ctx, ::fixy::spawn::waiting_parts(::fixy::concurrent::RangeCount{2}),
                                       ::fixy::concurrent::WorkBudget{.read_bytes = 64}, std::move(region),
                                       ::fixy::spawn::ShardCount{2}, ::fixy::spawn::reads(),
                                       [table = rig::make_items()](auto, auto) noexcept { static_cast<void>(table); });
    return 0;
}
