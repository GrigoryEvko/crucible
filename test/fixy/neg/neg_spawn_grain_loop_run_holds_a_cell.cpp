// Negative compile test.  This file must fail to compile.
//
// Each range of a grain loop holds the whole run of the loop.  Range 0 waits for the word
// of the first flag, which a later range raises.  The gate reads the elements of the run.

#include "../pool_host_rig.h"
#include "../sibling_wait_rig.h"

namespace waits = sibling_wait_rig;

int main() {
    ::fixy::Box<pool_host_rig::Host> const host = pool_host_rig::mint_host();
    ::fixy::HeapArray<waits::Flag> const flags = waits::make_flags();
    ::fixy::View<waits::Flag const> const run = flags.view();
    static_cast<void>(waits::core::with_mut(waits::make_flags(), [&host, run](auto slots) noexcept {
        auto const wait = [](auto range) noexcept {
            waits::wait_or_signal(range.first().raw() == 0, (*range.run().begin()).raised);
        };
        static_cast<void>(::fixy::spawn::for_each_grain_range<waits::core::GrainInputs::Run>(
            waits::grant_pool(), ::fixy::spawn::independent_parts(*host), waits::kBudget, waits::kPlan, run,
            std::move(slots), ::fixy::spawn::cuts(), wait));
    }));
    return 0;
}
