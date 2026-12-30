// Negative compile test.  This file must fail to compile.
//
// The shape of a call is a fact of the host, so a program takes it from the parallelism
// rule.  Only a test states the shape, so the door asks for a context that owns Test.  A
// background context owns none.

#include "../stored_borrow_rig.h"

namespace rig = stored_borrow_rig;

int main() {
    return rig::read_after_pool([](rig::Worker& caller, rig::Cell&) noexcept {
        ::fixy::concurrent::TaskScope const scope{};
        constexpr ::fixy::concurrent::CallShape shape{.most_ranges = ::fixy::concurrent::RangeCount{2}};
        static_cast<void>(caller
                              .for_each_waiting_span(rig::LoopCtx{rig::eff::testing::bg()},
                                                     "a loop with no test authority", scope,
                                                     rig::core::GrainPlan<1>{::fixy::ElementCount{4}}, shape,
                                                     [](rig::Worker&, ::fixy::concurrent::GrainSpan) noexcept {})
                              .is_ok());
    });
}
