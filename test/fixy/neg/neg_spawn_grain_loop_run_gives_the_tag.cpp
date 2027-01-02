// Negative compile test.  This file must fail to compile.
//
// The elements of the run of a grain loop hold the tag of Nondet, and the body captures a
// tally.  A range takes the tag from the run and waits at the tally for a later range.

#include "../pool_host_rig.h"
#include "../sibling_wait_rig.h"

namespace waits = sibling_wait_rig;

int main() {
    ::fixy::Box<pool_host_rig::Host> const host = pool_host_rig::mint_host();
    waits::Tally const tally{};
    ::fixy::HeapArray<waits::Tagged> const tagged = waits::make_tagged(64);
    ::fixy::View<waits::Tagged const> const run = tagged.view();
    static_cast<void>(waits::core::with_mut(waits::make_tagged(64), [&host, &tally, run](auto slots) noexcept {
        auto const wait = [&tally](auto range) noexcept { waits::add_and_wait(tally, (*range.run().begin()).tag, 2); };
        static_cast<void>(::fixy::spawn::for_each_grain_range<waits::core::GrainInputs::Run>(
            waits::grant_pool(), ::fixy::spawn::independent_parts(*host), waits::kBudget, waits::kPlan, run,
            std::move(slots), ::fixy::spawn::cuts(), wait));
    }));
    return 0;
}
