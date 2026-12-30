// Negative compile test.  This file must fail to compile.
//
// The near half of a join waits for a word that the far half writes.  The joiner runs the
// near half first, so with no free member the far half never starts, and the wait never
// ends.  The join refuses a half that reaches an object on which it can wait.

#include <foundation/Platform.h>

#include "../stored_borrow_rig.h"

namespace rig = stored_borrow_rig;

int main() {
    return rig::read_after_pool([](rig::Worker& caller, rig::Cell&) noexcept {
        ::fixy::Atomic<int> started{0};
        caller.join(
            [&started](rig::Worker&) noexcept {
                while (started.load_acquire() == 0)
                    CRUCIBLE_SPIN_PAUSE;
            },
            [](rig::Worker&) noexcept {});
    });
}
