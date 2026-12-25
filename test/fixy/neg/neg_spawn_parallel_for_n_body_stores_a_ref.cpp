// Negative compile test.  This file must fail to compile.
//
// A body of mint_parallel_for_n stores a Ref of its own local in a cell of its
// caller.  The frame of each shard ends inside the loop, so rule 11 of
// foundation/Closure.h refuses the capture.  mint_parallel_for has the same
// policy.

#include <fixy/concurrent/Spawn.h>

#include "../stored_borrow_rig.h"

namespace rig = stored_borrow_rig;

int main() {
    rig::LoopCtx const ctx{rig::eff::testing::bg()};
    auto const back = ::fixy::with_region<rig::Written>(rig::make_items(), [&ctx](auto region) noexcept {
        rig::Cell cell{rig::Slot{rig::core::none}};
        auto whole = ::fixy::spawn::mint_parallel_for_n(
            ctx, ::fixy::spawn::waiting_parts(::fixy::concurrent::RangeCount{2}),
            ::fixy::concurrent::WorkBudget{.read_bytes = 64}, std::move(region), ::fixy::spawn::ShardCount{2},
            ::fixy::spawn::reads(), [&cell](auto, auto) noexcept {
                rig::Number const local{};
                rig::Cell& target = cell;
                target.store_release(rig::core::some(rig::core::to(local)));
            });
        int const number = rig::read_number(cell);
        return ::fixy::Record{int{number}, std::move(whole)};
    });
    return back.at(rig::core::index<0>());
}
