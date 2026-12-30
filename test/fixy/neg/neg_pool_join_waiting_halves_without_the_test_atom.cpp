// Negative compile test.  This file must fail to compile.
//
// Two halves that wait for each other end only when another member takes the far half.
// Only a test keeps a member free on purpose, so the door asks for a context that owns
// Test.  A background context owns none.

#include "../stored_borrow_rig.h"

namespace rig = stored_borrow_rig;

int main() {
    return rig::read_after_pool([](rig::Worker& caller, rig::Cell&) noexcept {
        caller.join_waiting_halves(
            rig::LoopCtx{rig::eff::testing::bg()}, "a join with no test authority", [](rig::Worker&) noexcept {},
            [](rig::Worker&) noexcept {});
    });
}
