// Negative compile test.  This file must fail to compile.
//
// A named body of a grain could keep a Ref of its own local in a mutable cell of its own.
// The pool calls the body through a const reference, so the caller still has the object and
// reads the cell after the loop.  Rule 11 of foundation/Closure.h reads the mutable
// members of such a body, also at the door that lets the grains of a test wait for each
// other.  It reads only the types, so this body keeps nothing.

#include <fixy/Ctx.h>

#include "../stored_borrow_rig.h"

namespace rig = stored_borrow_rig;

struct KeepsNumber {
    mutable rig::Cell kept{rig::Slot{rig::core::none}};
    void operator()(rig::Worker&, rig::core::GrainId) const noexcept {}
};

int main() {
    return rig::read_after_pool([](rig::Worker& caller, rig::Cell& cell) noexcept {
        ::fixy::concurrent::TaskScope scope{};
        KeepsNumber const grain{};
        static_cast<void>(caller
                              .for_each_waiting_grain(::fixy::TestRunnerCtx{rig::eff::testing::test()},
                                                      "a grain that can keep a borrow", scope,
                                                      rig::core::GrainPlan<1>{::fixy::ElementCount{4}}, grain)
                              .is_ok());
        cell.store_release(grain.kept.load_acquire());
    });
}
