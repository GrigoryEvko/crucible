// Negative compile test.  This file must fail to compile.
//
// The type of the output states three units, and the type of the parts states four waiting
// ranges.  A range would wait for a fourth one that does not exist.

#include "../sibling_wait_rig.h"

namespace waits = sibling_wait_rig;

int main() {
    static_cast<void>(::fixy::build_fixed_array<float, 3>([](auto out) noexcept {
        auto const take_part = [](auto part) noexcept { static_cast<void>(part); };
        static_cast<void>(::fixy::spawn::for_each_cut(waits::kCtx, ::fixy::spawn::waiting_parts<4>(), waits::kBudget,
                                                      waits::core::GrainPlan<1>{::fixy::ElementCount{3}},
                                                      ::fixy::spawn::cuts(std::move(out)), ::fixy::spawn::windows(),
                                                      take_part));
    }));
    return 0;
}
