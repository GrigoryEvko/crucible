// Negative compile test.  This file must fail to compile.
//
// The type of the slots states three grains, and the type of the parts states four waiting
// ranges.  A range would wait for a fourth one that does not exist.

#include "../sibling_wait_rig.h"

namespace waits = sibling_wait_rig;

int main() {
    ::fixy::FixedArray<float, 3> const items{1.0F, 2.0F, 3.0F};
    ::fixy::View<float const> const run = items.view();
    static_cast<void>(::fixy::build_fixed_array<float, 3>([run](auto slots) noexcept {
        static_cast<void>(::fixy::spawn::for_each_grain_range<waits::core::GrainInputs::Run>(
            waits::grant_pool(), ::fixy::spawn::waiting_parts<4>(), waits::kBudget,
            waits::core::GrainPlan<1>{::fixy::ElementCount{3}}, run, std::move(slots), ::fixy::spawn::cuts(),
            [](auto range) noexcept { static_cast<void>(range); }));
    }));
    return 0;
}
