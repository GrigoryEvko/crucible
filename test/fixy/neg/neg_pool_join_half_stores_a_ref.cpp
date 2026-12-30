// Negative compile test.  This file must fail to compile.
//
// The near half of a join could store a Ref of its own local in a cell of its caller.
// The cell is atomic, so no race rule refuses the capture.  The half ends inside
// the join, so rule 11 of foundation/Closure.h refuses it.  The rule reads only the
// types, so this half stores nothing.  The door of a test asks nothing about waits, so
// rule 11 gives the reason.

#include <fixy/Ctx.h>

#include "../stored_borrow_rig.h"

namespace rig = stored_borrow_rig;

int main() {
    return rig::read_after_pool([](rig::Worker& caller, rig::Cell& cell) noexcept {
        caller.join_waiting_halves(
            ::fixy::TestRunnerCtx{rig::eff::testing::test()}, "a half that can store a borrow",
            [&cell](rig::Worker&) noexcept { static_cast<void>(cell); }, [](rig::Worker&) noexcept {});
    });
}
