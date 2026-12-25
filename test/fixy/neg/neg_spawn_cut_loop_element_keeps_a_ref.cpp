// Negative compile test.  This file must fail to compile.
//
// A body of for_each_cut captures nothing, and it stores a Ref of its own local
// in the part of a cut output that the loop lends.  The frame of each body ends
// before the caller reads the output, so the loop refuses an element that can
// keep a borrow (design note 6 of fixy/concurrent/Spawn.h).

#include <fixy/concurrent/Spawn.h>

#include "../stored_borrow_rig.h"

namespace rig = stored_borrow_rig;

int main() {
    rig::LoopCtx const ctx{rig::eff::testing::bg()};
    auto const back = rig::core::with_mut(rig::make_empty_elements(), [&ctx](auto run) noexcept {
        static_cast<void>(::fixy::spawn::for_each_cut(
            ctx, ::fixy::spawn::waiting_parts(), ::fixy::concurrent::WorkBudget{.read_bytes = 64},
            rig::core::GrainPlan<1>{::fixy::ElementCount{64}}, ::fixy::spawn::cuts(std::move(run)),
            ::fixy::spawn::windows(), [](auto part) noexcept {
                rig::SharedNumber const local{};
                for (rig::Element& element : part) {
                    element = rig::core::some(rig::core::to(local));
                }
            }));
    });
    return rig::sum_numbers(back);
}
