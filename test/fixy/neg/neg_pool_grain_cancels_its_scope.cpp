// Negative compile test.  This file must fail to compile.
//
// A grain cancels the scope of its loop.  Another grain could wait for that cancel, and the
// time of the cancel decides which grains run.  The loop refuses a body that can write the
// scope.  A grain that must stop the loop gives an error.

#include "../stored_borrow_rig.h"

namespace rig = stored_borrow_rig;

int main() {
    return rig::read_after_pool([](rig::Worker& caller, rig::Cell&) noexcept {
        ::fixy::concurrent::TaskScope scope{};
        auto const grain = [&scope](rig::Worker&, rig::core::GrainId at) noexcept {
            if (at.raw() == 2) scope.cancel();
        };
        static_cast<void>(
            caller.for_each_grain(scope, rig::core::GrainPlan<1>{::fixy::ElementCount{4}}, grain).is_ok());
    });
}
