// Negative compile test.  This file must fail to compile.
//
// A map of reduce_grains could store a Ref of its own local in a cell of its caller
// beside the value that it gives.  The frame of each map ends inside the reduction, so
// the Ref would dangle.  The cell is an Atomic, on which another map could also wait, so
// rule 13 of foundation/Closure.h refuses the capture before rule 11 does.  The rules read
// only the types, so this map stores nothing.

#include "../stored_borrow_rig.h"

namespace rig = stored_borrow_rig;

int main() {
    return rig::read_after_pool([](rig::Worker& caller, rig::Cell& cell) noexcept {
        ::fixy::concurrent::TaskScope scope{};
        auto const map = [&cell](rig::core::GrainId) noexcept {
            static_cast<void>(cell);
            return 1;
        };
        auto const combine = [](int first, int second) noexcept { return first + second; };
        static_cast<void>(
            caller.reduce_grains<4>(scope, rig::core::GrainPlan<1>{::fixy::ElementCount{4}}, map, combine).is_ok());
    });
}
