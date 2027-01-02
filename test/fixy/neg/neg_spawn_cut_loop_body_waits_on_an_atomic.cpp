// Negative compile test.  This file must fail to compile.
//
// A long part of a loop of cuts waits for a word that a short part writes.  One thread can
// run two independent ranges, so the loop refuses the body.

#include "../pool_host_rig.h"
#include "../sibling_wait_rig.h"

namespace waits = sibling_wait_rig;

int main() {
    ::fixy::Box<pool_host_rig::Host> const host = pool_host_rig::mint_host();
    waits::Word word{0};
    static_cast<void>(waits::core::with_mut(waits::rig::make_items(), [&host, &word](auto out) noexcept {
        auto const wait_or_signal = [&word](auto part) noexcept { waits::wait_or_signal(part.size() > 1, word); };
        static_cast<void>(::fixy::spawn::for_each_cut(waits::grant_pool(), ::fixy::spawn::independent_parts(*host),
                                                      waits::kBudget, waits::kPlan, ::fixy::spawn::cuts(std::move(out)),
                                                      ::fixy::spawn::windows(), wait_or_signal));
    }));
    return 0;
}
