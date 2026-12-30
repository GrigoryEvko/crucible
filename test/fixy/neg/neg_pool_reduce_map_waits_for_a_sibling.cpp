// Negative compile test.  This file must fail to compile.
//
// The map of grain 0 waits for a word that the map of grain 1 writes.  A caller with no free
// member runs the grains itself, in order, so grain 1 never starts and the wait never ends.
// The reduce refuses a map that can write an object on which another map can wait.

#include <foundation/Platform.h>

#include "../stored_borrow_rig.h"

namespace rig = stored_borrow_rig;

int main() {
    return rig::read_after_pool([](rig::Worker& caller, rig::Cell&) noexcept {
        ::fixy::concurrent::TaskScope const scope{};
        ::fixy::Atomic<int> started{0};
        auto const map = [&started](rig::core::GrainId grain) noexcept {
            if (grain.raw() != 0) started.store_release(1);
            while (started.load_acquire() == 0)
                CRUCIBLE_SPIN_PAUSE;
            return 1;
        };
        auto const combine = [](int first, int second) noexcept { return first + second; };
        static_cast<void>(
            caller.reduce_grains<4>(scope, rig::core::GrainPlan<1>{::fixy::ElementCount{4}}, map, combine).is_ok());
    });
}
