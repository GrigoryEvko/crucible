// Negative compile test.  This file must fail to compile.
//
// waiting_parts() states no count of ranges, and a loop of cuts takes only waiting ranges
// of a stated count.

#include "../sibling_wait_rig.h"

namespace waits = sibling_wait_rig;

int main() {
    static_cast<void>(waits::core::with_mut(waits::rig::make_items(), [](auto out) noexcept {
        auto const take_part = [](auto part) noexcept { static_cast<void>(part); };
        static_cast<void>(::fixy::spawn::for_each_cut(waits::grant_pool(), ::fixy::spawn::waiting_parts(),
                                                      waits::kBudget, waits::kPlan, ::fixy::spawn::cuts(std::move(out)),
                                                      ::fixy::spawn::windows(), take_part));
    }));
    return 0;
}
