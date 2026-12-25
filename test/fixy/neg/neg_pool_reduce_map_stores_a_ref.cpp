// Negative compile test.  This file must fail to compile.
//
// A map of reduce_grains stores a Ref of its own local in a cell of its caller
// beside the value that it gives.  The frame of each map ends inside the
// reduction, so rule 11 of foundation/Closure.h refuses the capture.

#include "../stored_borrow_rig.h"

namespace rig = stored_borrow_rig;

int main() {
    return rig::read_after_pool([](rig::Worker& caller, rig::Cell& cell) noexcept {
        ::fixy::concurrent::TaskScope scope{};
        auto const map = [&cell](rig::core::GrainId) noexcept {
            rig::Number const local{};
            rig::Cell& target = cell;
            target.store_release(rig::core::some(rig::core::to(local)));
            return 1;
        };
        auto const combine = [](int first, int second) noexcept { return first + second; };
        static_cast<void>(
            caller.reduce_grains<4>(scope, rig::core::GrainPlan<1>{::fixy::ElementCount{4}}, map, combine).is_ok());
    });
}
