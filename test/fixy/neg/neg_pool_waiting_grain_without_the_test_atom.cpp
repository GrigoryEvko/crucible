// Negative compile test.  This file must fail to compile.
//
// Grains that wait for each other end only when enough members take part.  Only a test
// keeps the members free on purpose, so the door asks for a context that owns Test.  A
// background context owns none.

#include "../stored_borrow_rig.h"

namespace rig = stored_borrow_rig;

int main() {
    return rig::read_after_pool([](rig::Worker& caller, rig::Cell&) noexcept {
        ::fixy::concurrent::TaskScope const scope{};
        static_cast<void>(caller
                              .for_each_waiting_grain(rig::LoopCtx{rig::eff::testing::bg()},
                                                      "a loop with no test authority", scope,
                                                      rig::core::GrainPlan<1>{::fixy::ElementCount{4}},
                                                      [](rig::Worker&, rig::core::GrainId) noexcept {})
                              .is_ok());
    });
}
