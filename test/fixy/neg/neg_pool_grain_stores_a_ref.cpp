// Negative compile test.  This file must fail to compile.
//
// A body of for_each_grain stores a Ref of its own local in a cell of its caller.
// The frame of each grain ends inside the loop, so rule 11 of
// foundation/Closure.h refuses the capture.

#include "../stored_borrow_rig.h"

namespace rig = stored_borrow_rig;

int main() {
    return rig::read_after_pool([](rig::Worker& caller, rig::Cell& cell) noexcept {
        ::fixy::concurrent::TaskScope scope{};
        auto const grain = [&cell](rig::Worker&, rig::core::GrainId) noexcept {
            rig::Number const local{};
            rig::Cell& target = cell;
            target.store_release(rig::core::some(rig::core::to(local)));
        };
        static_cast<void>(
            caller.for_each_grain(scope, rig::core::GrainPlan<1>{::fixy::ElementCount{4}}, grain).is_ok());
    });
}
