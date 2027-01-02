// Negative compile test.  This file must fail to compile.
//
// Each unit of the cut output of a grain loop names the one word of the caller, so a range
// can wait there for a later range.  The run and the slots hold plain numbers.

#include "../pool_host_rig.h"
#include "../sibling_wait_rig.h"

namespace waits = sibling_wait_rig;

int main() {
    ::fixy::Box<pool_host_rig::Host> const host = pool_host_rig::mint_host();
    waits::NamedWord word{};
    ::fixy::HeapArray<float> const items = waits::rig::make_items();
    ::fixy::View<float const> const run = items.view();
    auto const wait = [](auto range, auto part) noexcept {
        waits::wait_or_signal(range.first().raw() == 0, (*part.begin()).word->raised);
    };
    static_cast<void>(waits::core::with_mut(waits::make_named<waits::NamedOutput>(word), [&](auto out) noexcept {
        static_cast<void>(waits::core::with_mut(waits::rig::make_items(), [&](auto slots) noexcept {
            static_cast<void>(::fixy::spawn::for_each_grain_range<waits::core::GrainInputs::Run>(
                waits::grant_pool(), ::fixy::spawn::independent_parts(*host), waits::kBudget, waits::kPlan, run,
                std::move(slots), ::fixy::spawn::cuts(std::move(out)), wait));
        }));
    }));
    return 0;
}
