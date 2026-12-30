// Negative compile test.  This file must fail to compile.
//
// A map of a reduce cancels the scope of the call.  Another map could wait for that cancel,
// and the time of the cancel decides which grains run.  The reduce refuses a map that can
// write the scope.  A map that only asks it takes the scope as const.

#include "../stored_borrow_rig.h"

namespace rig = stored_borrow_rig;

int main() {
    return rig::read_after_pool([](rig::Worker& caller, rig::Cell&) noexcept {
        ::fixy::concurrent::TaskScope scope{};
        auto const map = [&scope](rig::core::GrainId grain) noexcept {
            if (grain.raw() == 2) scope.cancel();
            return 1;
        };
        auto const combine = [](int first, int second) noexcept { return first + second; };
        static_cast<void>(
            caller.reduce_grains<4>(scope, rig::core::GrainPlan<1>{::fixy::ElementCount{4}}, map, combine).is_ok());
    });
}
