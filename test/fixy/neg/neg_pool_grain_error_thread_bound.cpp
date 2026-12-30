// Negative compile test.  This file must fail to compile.
//
// The error of a map of map_grains states thread_bound{}.  Another member runs the grain,
// and the caller gets the error, so the value would leave its thread.  GrainErrorValue
// asks for a value that can cross, and the map fails GrainMap.

#include "../stored_borrow_rig.h"
#include "../thread_token_rig.h"

namespace rig = stored_borrow_rig;
using Error = thread_token_rig::BoundSlot;

int main() {
    return rig::read_after_pool([](rig::Worker& caller, rig::Cell&) noexcept {
        ::fixy::concurrent::TaskScope const scope{};
        auto const map = [](rig::Worker&, rig::core::GrainId) noexcept -> ::fixy::Result<int, Error> {
            return ::fixy::err(Error{.slot = 1});
        };
        static_cast<void>(caller
                              .map_grains(rig::eff::testing::test().alloc, scope,
                                          rig::core::GrainPlan<1>{::fixy::ElementCount{4}}, map)
                              .is_ok());
    });
}
