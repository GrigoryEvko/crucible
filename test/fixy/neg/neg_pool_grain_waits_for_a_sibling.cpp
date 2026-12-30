// Negative compile test.  This file must fail to compile.
//
// Grain 0 waits for a word that grain 1 writes.  A caller with no free member runs the
// grains itself, in order, so grain 1 never starts and the wait never ends.  The loop
// refuses a body that can write an object on which another grain can wait.

#include <foundation/Platform.h>

#include "../stored_borrow_rig.h"

namespace rig = stored_borrow_rig;

int main() {
    return rig::read_after_pool([](rig::Worker& caller, rig::Cell&) noexcept {
        ::fixy::concurrent::TaskScope const scope{};
        ::fixy::Atomic<int> started{0};
        auto const grain = [&started](rig::Worker&, rig::core::GrainId at) noexcept {
            if (at.raw() != 0) started.store_release(1);
            while (started.load_acquire() == 0)
                CRUCIBLE_SPIN_PAUSE;
        };
        static_cast<void>(
            caller.for_each_grain(scope, rig::core::GrainPlan<1>{::fixy::ElementCount{4}}, grain).is_ok());
    });
}
