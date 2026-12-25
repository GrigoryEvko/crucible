// Negative compile test.  This file must fail to compile.
//
// The far half of a join, which a thief can run, stores a Ref of its own local in
// a cell of its caller.  The join gives the check each half, so rule 11 of
// foundation/Closure.h refuses the capture and names it.

#include "../stored_borrow_rig.h"

namespace rig = stored_borrow_rig;

int main() {
    return rig::read_after_pool([](rig::Worker& caller, rig::Cell& cell) noexcept {
        caller.join([](rig::Worker&) noexcept {},
                    [&cell](rig::Worker&) noexcept {
                        rig::Number const local{};
                        rig::Cell& target = cell;
                        target.store_release(rig::core::some(rig::core::to(local)));
                    });
    });
}
