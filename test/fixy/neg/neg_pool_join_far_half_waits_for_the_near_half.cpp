// Negative compile test.  This file must fail to compile.
//
// The far half of a join waits for a word that the near half writes.  This wait would end,
// because the joiner always runs the near half.  But no type tells the direction of a wait,
// so the join refuses the far half with the same reason as the near one.

#include <foundation/Platform.h>

#include "../stored_borrow_rig.h"

namespace rig = stored_borrow_rig;

int main() {
    return rig::read_after_pool([](rig::Worker& caller, rig::Cell&) noexcept {
        ::fixy::Atomic<int> started{0};
        caller.join([](rig::Worker&) noexcept {},
                    [&started](rig::Worker&) noexcept {
                        while (started.load_acquire() == 0)
                            CRUCIBLE_SPIN_PAUSE;
                    });
    });
}
