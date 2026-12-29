// Negative compile test.  This file must fail to compile.
//
// A body of for_each_cut stores a Ref of its own local in a cell of its caller.
// The frame of each body ends inside the loop, so rule 11 of
// foundation/Closure.h refuses the capture.

#include <fixy/concurrent/Spawn.h>

#include "../stored_borrow_rig.h"

namespace rig = stored_borrow_rig;

int main() {
    rig::LoopCtx const ctx{rig::eff::testing::bg()};
    auto const back = rig::core::with_mut(rig::make_items(), [&ctx](auto run) noexcept -> int {
        rig::Cell cell{rig::Slot{rig::core::none}};
        static_cast<void>(::fixy::spawn::for_each_cut(
            ctx, ::fixy::spawn::waiting_parts<2>(), ::fixy::concurrent::WorkBudget{.read_bytes = 64},
            rig::core::GrainPlan<1>{::fixy::ElementCount{64}}, ::fixy::spawn::cuts(std::move(run)),
            ::fixy::spawn::windows(), [&cell](auto, auto const&...) noexcept {
                rig::Number const local{};
                rig::Cell& target = cell;
                target.store_release(rig::core::some(rig::core::to(local)));
            }));
        return rig::read_number(cell);
    });
    return back.at(rig::core::index<0>());
}
