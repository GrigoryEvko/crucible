// Negative compile test.  This file must fail to compile.
//
// The map of a grain gives a Ref.  Another member runs the grain, and no type tells whose
// object the Ref names.  A Ref of a local of the grain would name a frame that ended before
// the caller reads the values.  So the value of a grain holds no borrow, and such a map
// fails GrainMap.

#include "../stored_borrow_rig.h"

namespace rig = stored_borrow_rig;

int main() {
    return rig::read_after_pool([](rig::Worker& caller, rig::Cell&) noexcept {
        ::fixy::concurrent::TaskScope const scope{};
        rig::Number const number{};
        auto const map = [&number](rig::Worker&, rig::core::GrainId) noexcept {
            return rig::Loan{rig::core::to(number)};
        };
        static_cast<void>(caller
                              .map_grains(rig::eff::testing::test().alloc, scope,
                                          rig::core::GrainPlan<1>{::fixy::ElementCount{4}}, map)
                              .is_ok());
    });
}
