// Negative compile test.  This file must fail to compile.
//
// A body of for_each_grain_range captures nothing, and it stores a Ref of its own
// local in its part of a cut output.  The run and the slots hold floats.  The frame
// of each body ends before the caller reads the output, so the loop refuses an
// element that can keep a borrow (design note 6 of fixy/concurrent/Spawn.h).

#include <fixy/concurrent/Spawn.h>

#include "../stored_borrow_rig.h"

namespace rig = stored_borrow_rig;

int main() {
    rig::LoopCtx const ctx{rig::eff::testing::bg()};
    ::fixy::HeapArray<float> const read = rig::make_items();
    auto const sum = rig::core::with_mut(rig::make_items(), [&ctx, run = read.view()](auto slots) noexcept -> int {
        auto const back = rig::core::with_mut(rig::make_empty_elements(), [&ctx, &slots, run](auto elements) noexcept {
            static_cast<void>(::fixy::spawn::for_each_grain_range<rig::core::GrainInputs::Run>(
                ctx, ::fixy::spawn::waiting_parts(), ::fixy::concurrent::WorkBudget{.read_bytes = 64},
                rig::core::GrainPlan<1>{::fixy::ElementCount{64}}, run, std::move(slots),
                ::fixy::spawn::cuts(std::move(elements)), [](auto range, auto part) noexcept {
                    static_cast<void>(std::move(range).take_out());
                    rig::SharedNumber const local{};
                    for (rig::Element& element : part) {
                        element = rig::core::some(rig::core::to(local));
                    }
                }));
        });
        return rig::sum_numbers(back);
    });
    return sum.at(rig::core::index<0>());
}
