// Negative compile test.  This file must fail to compile.
//
// The range of grain 0 waits for a word that a later range writes.  One thread can run two
// independent ranges, so the grain loop refuses the body.

#include "../pool_host_rig.h"
#include "../sibling_wait_rig.h"

namespace waits = sibling_wait_rig;

int main() {
    ::fixy::Box<pool_host_rig::Host> const host = pool_host_rig::mint_host();
    waits::Word word{0};
    ::fixy::HeapArray<float> const items = waits::rig::make_items();
    ::fixy::View<float const> const run = items.view();
    static_cast<void>(waits::core::with_mut(waits::rig::make_items(), [&host, &word, run](auto slots) noexcept {
        static_cast<void>(::fixy::spawn::for_each_grain_range<waits::core::GrainInputs::Run>(
            waits::grant_pool(), ::fixy::spawn::independent_parts(*host), waits::kBudget, waits::kPlan, run,
            std::move(slots), ::fixy::spawn::cuts(),
            [&word](auto range) noexcept { waits::wait_or_signal(range.first().raw() == 0, word); }));
    }));
    return 0;
}
