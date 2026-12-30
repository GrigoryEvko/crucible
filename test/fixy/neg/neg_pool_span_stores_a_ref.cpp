// Negative compile test.  This file must fail to compile.
//
// A body of a loop of spans could store a Ref of its own local in a cell of its caller.
// The frame of each span ends inside the loop, so rule 11 of
// foundation/Closure.h refuses the capture.  The rule reads only the types, so this
// body stores nothing.

#include <fixy/Ctx.h>

#include "../stored_borrow_rig.h"

namespace rig = stored_borrow_rig;

int main() {
    return rig::read_after_pool([](rig::Worker& caller, rig::Cell& cell) noexcept {
        ::fixy::concurrent::TaskScope scope{};
        constexpr ::fixy::concurrent::CallShape shape{.most_ranges = ::fixy::concurrent::RangeCount{2}};
        auto const span = [&cell](rig::Worker&, ::fixy::concurrent::GrainSpan) noexcept { static_cast<void>(cell); };
        static_cast<void>(caller
                              .for_each_waiting_span(::fixy::TestRunnerCtx{rig::eff::testing::test()},
                                                     "the fixture states two ranges", scope,
                                                     rig::core::GrainPlan<1>{::fixy::ElementCount{4}}, shape, span)
                              .is_ok());
    });
}
