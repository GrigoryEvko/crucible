// Negative compile test.  This file must fail to compile.
//
// Each unit of the cut output of a grain loop holds the tag of Nondet, and the body captures
// a tally.  The run and the slots hold plain numbers, so only the output gives the tag.

#include "../pool_host_rig.h"
#include "../sibling_wait_rig.h"

namespace waits = sibling_wait_rig;

int main() {
    ::fixy::Box<pool_host_rig::Host> const host = pool_host_rig::mint_host();
    waits::Tally const tally{};
    ::fixy::HeapArray<float> const items = waits::rig::make_items();
    ::fixy::View<float const> const run = items.view();
    auto const wait = [&tally](auto, auto part) noexcept { waits::add_and_wait(tally, (*part.begin()).tag, 2); };
    static_cast<void>(waits::core::with_mut(waits::make_tagged(64), [&](auto out) noexcept {
        static_cast<void>(waits::core::with_mut(waits::rig::make_items(), [&](auto slots) noexcept {
            static_cast<void>(::fixy::spawn::for_each_grain_range<waits::core::GrainInputs::Run>(
                waits::grant_pool(), ::fixy::spawn::independent_parts(*host), waits::kBudget, waits::kPlan, run,
                std::move(slots), ::fixy::spawn::cuts(std::move(out)), wait));
        }));
    }));
    return 0;
}
