// Negative compile test.  This file must fail to compile.
//
// The map of a reduce gives a value that states not_sendable{}.  Its 4 bytes copy trivially,
// so they fit the slot of the grain, but the caller would read a number of the thread of
// another member.  The value of a map crosses, so the map fails ReduceMap.

#include "../stored_borrow_rig.h"
#include "../thread_token_rig.h"

namespace rig = stored_borrow_rig;
using Slot = thread_token_rig::SlotOfThread;

int main() {
    return rig::read_after_pool([](rig::Worker& caller, rig::Cell&) noexcept {
        ::fixy::concurrent::TaskScope const scope{};
        auto const map = [](rig::core::GrainId) noexcept { return Slot{.slot = 1}; };
        auto const take_first = [](Slot first, Slot) noexcept { return first; };
        static_cast<void>(
            caller.reduce_grains<4>(scope, rig::core::GrainPlan<1>{::fixy::ElementCount{4}}, map, take_first).is_ok());
    });
}
