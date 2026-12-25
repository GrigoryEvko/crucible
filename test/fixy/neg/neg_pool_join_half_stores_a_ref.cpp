// Negative compile test.  This file must fail to compile.
//
// The near half of a join stores a Ref of its own local in a cell of its caller.
// The cell is atomic, so no race rule refuses the capture.  The half ends inside
// the join, so rule 11 of foundation/Closure.h refuses it.

#include "../stored_borrow_rig.h"

namespace rig = stored_borrow_rig;

int main() {
    return rig::read_after_pool([](rig::Worker& caller, rig::Cell& cell) noexcept {
        caller.join(
            [&cell](rig::Worker&) noexcept {
                rig::Number const local{};
                rig::Cell& target = cell;
                target.store_release(rig::core::some(rig::core::to(local)));
            },
            [](rig::Worker&) noexcept {});
    });
}
