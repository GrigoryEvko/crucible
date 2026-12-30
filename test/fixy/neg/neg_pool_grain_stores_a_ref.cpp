// Negative compile test.  This file must fail to compile.
//
// A body of a grain could store a Ref of its own local in a cell of its caller.  The
// frame of each grain ends inside the loop, so rule 11 of foundation/Closure.h refuses the
// capture, also at the door that lets the grains of a test wait for each other.  The rule
// reads only the types, so this body stores nothing.

#include <fixy/Ctx.h>

#include "../stored_borrow_rig.h"

namespace rig = stored_borrow_rig;

int main() {
    return rig::read_after_pool([](rig::Worker& caller, rig::Cell& cell) noexcept {
        ::fixy::concurrent::TaskScope scope{};
        auto const grain = [&cell](rig::Worker&, rig::core::GrainId) noexcept { static_cast<void>(cell); };
        static_cast<void>(caller
                              .for_each_waiting_grain(::fixy::TestRunnerCtx{rig::eff::testing::test()},
                                                      "a grain that can store a borrow", scope,
                                                      rig::core::GrainPlan<1>{::fixy::ElementCount{4}}, grain)
                              .is_ok());
    });
}
