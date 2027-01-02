// Negative compile test.  This file must fail to compile.
//
// Each unit of the cut output names the one word of the caller, so a range can wait there
// for a later range.  The gate asks the elements of each output of a loop of cuts.

#include "../pool_host_rig.h"
#include "../sibling_wait_rig.h"

namespace waits = sibling_wait_rig;

int main() {
    ::fixy::Box<pool_host_rig::Host> const host = pool_host_rig::mint_host();
    waits::NamedWord word{};
    static_cast<void>(waits::core::with_mut(waits::make_named<waits::NamedOutput>(word), [&host](auto out) noexcept {
        auto const wait = [](auto part) noexcept { waits::wait_or_signal(true, (*part.begin()).word->raised); };
        static_cast<void>(::fixy::spawn::for_each_cut(waits::grant_pool(), ::fixy::spawn::independent_parts(*host),
                                                      waits::kBudget, waits::kPlan, ::fixy::spawn::cuts(std::move(out)),
                                                      ::fixy::spawn::windows(), wait));
    }));
    return 0;
}
