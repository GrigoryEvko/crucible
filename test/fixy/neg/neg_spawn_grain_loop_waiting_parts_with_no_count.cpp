// Negative compile test.  This file must fail to compile.
//
// waiting_parts() states no count of ranges.  A body of a grain loop that waits for a
// sibling would then not know how many ranges run, so the loop takes only a stated count.

#include "../sibling_wait_rig.h"

namespace waits = sibling_wait_rig;

int main() {
    ::fixy::HeapArray<float> const items = waits::rig::make_items();
    ::fixy::View<float const> const run = items.view();
    static_cast<void>(waits::core::with_mut(waits::rig::make_items(), [run](auto slots) noexcept {
        static_cast<void>(::fixy::spawn::for_each_grain_range<waits::core::GrainInputs::Run>(
            waits::grant_pool(), ::fixy::spawn::waiting_parts(), waits::kBudget, waits::kPlan, run, std::move(slots),
            ::fixy::spawn::cuts(), [](auto range) noexcept { static_cast<void>(range); }));
    }));
    return 0;
}
