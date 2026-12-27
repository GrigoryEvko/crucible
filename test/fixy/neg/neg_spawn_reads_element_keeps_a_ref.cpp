// Negative compile test.  This file must fail to compile.
//
// The element of an input states that two threads can share it, and a const door of it
// keeps a Ref in a cell.  The body of the loop stores a Ref of its own local there, and
// the frame of the region reads the cell after the loop.  So reads() refuses the input
// (design note 6 of fixy/concurrent/Spawn.h).

#include <fixy/concurrent/Spawn.h>

#include "../stored_borrow_rig.h"

namespace rig = stored_borrow_rig;
namespace spawn = ::fixy::spawn;

int main() {
    rig::LoopCtx const ctx{rig::eff::testing::bg()};
    auto const store_local = [](auto, auto, auto const& read) noexcept {
        rig::SharedNumber const local{};
        for (rig::KeepsARef const& input : read) {
            input.keep(local);
        }
    };
    // The body states its result, so the refusal of reads() is the one error of the fixture.
    auto const run = [&ctx, store_local]<class Region>(Region region) noexcept -> Region {
        ::fixy::FixedArray<rig::KeepsARef, 1> const inputs{};
        auto whole = spawn::mint_parallel_for_n(ctx, spawn::waiting_parts(::fixy::concurrent::RangeCount{2}),
                                                ::fixy::concurrent::WorkBudget{.read_bytes = 64}, std::move(region),
                                                spawn::ShardCount{2}, spawn::reads(inputs), store_local);
        CRUCIBLE_FATAL_INVARIANT(inputs.at(rig::core::index<0>()).read() == 7);
        return whole;
    };
    static_cast<void>(::fixy::with_region<rig::Written>(rig::make_items(), run));
    return 0;
}
