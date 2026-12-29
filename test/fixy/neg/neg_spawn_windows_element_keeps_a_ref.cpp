// Negative compile test.  This file must fail to compile.
//
// The element of a window states that two threads can share it, and a const door of it
// keeps a Ref in a cell.  The body of the cut loop stores a Ref of its own local there,
// and the frame of the output reads the cell after the loop.  So windows() refuses the
// input (design note 8 of fixy/concurrent/Spawn.h).

#include <fixy/concurrent/Spawn.h>
#include <foundation/core/Strided.h>
#include <foundation/core/Walk.h>

#include "../stored_borrow_rig.h"

namespace rig = stored_borrow_rig;
namespace spawn = ::fixy::spawn;

int main() {
    rig::LoopCtx const ctx{rig::eff::testing::bg()};
    auto const store_local = [](auto, auto const& read) noexcept {
        rig::SharedNumber const local{};
        static_cast<void>(::fixy::walk([&local](rig::KeepsARef const& input) noexcept { input.keep(local); }, read));
    };
    static_cast<void>(rig::core::with_mut(rig::make_items(), [&ctx, store_local](auto out) noexcept {
        ::fixy::FixedArray<rig::KeepsARef, 64> const inputs{};
        ::fixy::FixedArray<std::size_t, 1> const sizes{64};
        ::fixy::FixedArray<std::size_t, 1> const strides{1};
        auto const window = rig::core::mint_strided_view(inputs.view(), sizes.view(), strides.view(), 0)
                                .expect("the view of each element fits the run");
        static_cast<void>(spawn::for_each_cut(ctx, spawn::waiting_parts<2>(),
                                              ::fixy::concurrent::WorkBudget{.read_bytes = 64},
                                              rig::core::GrainPlan<1>{::fixy::ElementCount{64}},
                                              spawn::cuts(std::move(out)), spawn::windows(window), store_local));
        CRUCIBLE_FATAL_INVARIANT(inputs.at(rig::core::index<0>()).read() == 7);
    }));
    return 0;
}
