// Negative compile test.  This file must fail to compile.
//
// The map of each grain adds to a count of its caller and gives the count.  Another map
// could wait for that count, and the value would depend on the schedule.  map_grains
// refuses the map, and its message names the value of the map as the place of the result.

#include "../stored_borrow_rig.h"

namespace rig = stored_borrow_rig;

int main() {
    return rig::read_after_pool([](rig::Worker& caller, rig::Cell&) noexcept {
        ::fixy::concurrent::TaskScope const scope{};
        ::fixy::Atomic<int> turns{0};
        auto const map = [&turns](rig::Worker&, rig::core::GrainId) noexcept { return turns.fetch_add_acq_rel(1); };
        static_cast<void>(caller
                              .map_grains(rig::eff::testing::test().alloc, scope,
                                          rig::core::GrainPlan<1>{::fixy::ElementCount{4}}, map)
                              .is_ok());
    });
}
