// Negative compile test.  This file must fail to compile.
//
// A body of mint_parallel_for_n captures nothing, and it stores a Ref of its own
// local in the elements that the loop lends.  The frame of each shard ends before
// the caller reads the elements, so the loop refuses an element that can keep a
// borrow (design note 6 of fixy/concurrent/Spawn.h).

#include <fixy/concurrent/Spawn.h>

#include "../stored_borrow_rig.h"

namespace rig = stored_borrow_rig;

int main() {
    rig::LoopCtx const ctx{rig::eff::testing::bg()};
    auto const fill = [](auto shard, auto) noexcept {
        rig::SharedNumber const local{};
        for (rig::Element& element : shard) {
            element = rig::core::some(rig::core::to(local));
        }
    };
    auto const back = ::fixy::with_region<rig::Written>(rig::make_empty_elements(), [&ctx, fill](auto region) noexcept {
        return ::fixy::spawn::mint_parallel_for_n(ctx, ::fixy::spawn::waiting_parts(::fixy::concurrent::RangeCount{2}),
                                                  ::fixy::concurrent::WorkBudget{.read_bytes = 64}, std::move(region),
                                                  ::fixy::spawn::ShardCount{2}, ::fixy::spawn::reads(), fill);
    });
    return rig::sum_numbers(back);
}
