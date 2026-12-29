// Negative compile test.  This file must fail to compile.
//
// A body of for_each_cut captures nothing, and it could store a Ref of its own local
// in the part of a cut output that the loop lends.  The frame of each body ends
// before the caller reads the output, so the loop refuses an element that can
// keep a borrow (design note 6 of fixy/concurrent/Spawn.h).  The loop reads only the
// types, so this body stores no Ref.

#include <fixy/concurrent/Spawn.h>

#include "../stored_borrow_rig.h"

namespace rig = stored_borrow_rig;

namespace {
// The run of the caller, whose elements can keep a Ref.
struct RunBrand final {};

[[maybe_unused]] void store_in_a_loop(rig::core::ViewMut<rig::Element, RunBrand>&& run) noexcept {
    rig::LoopCtx const ctx{rig::eff::testing::bg()};
    static_cast<void>(::fixy::spawn::for_each_cut(
        ctx, ::fixy::spawn::waiting_parts<2>(), ::fixy::concurrent::WorkBudget{.read_bytes = 64},
        rig::core::GrainPlan<1>{::fixy::ElementCount{64}}, ::fixy::spawn::cuts(std::move(run)),
        ::fixy::spawn::windows(), [](auto part) noexcept {
            for (rig::Element& element : part) {
                element = rig::Element{rig::core::none};
            }
        }));
}
}  // namespace

int main() { return 0; }
