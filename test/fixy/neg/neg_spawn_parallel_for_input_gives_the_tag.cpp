// Negative compile test.  This file must fail to compile.
//
// The body captures only a tally, which passes with no tag of Nondet.  The input gives it
// the tag, so part 0 can read the tally and wait there for the add of part 1.  One tag
// counts for the whole call.

#include "../pool_host_rig.h"
#include "../sibling_wait_rig.h"

namespace waits = sibling_wait_rig;

int main() {
    ::fixy::Box<pool_host_rig::Host> const host = pool_host_rig::mint_host();
    waits::Tally const tally{};
    ::fixy::FixedArray<waits::Tag, 1> const tags{waits::make_tag()};
    auto const wait = [&tally](auto, auto, auto run) noexcept {
        for (waits::Tag const& tag : run)
            waits::add_and_wait(tally, tag, 2);
    };
    auto const run_loop = [&host, &tags, wait](auto region) noexcept {
        return ::fixy::spawn::mint_parallel_for<2>(waits::grant_pool(), ::fixy::spawn::independent_parts(*host),
                                                   waits::kBudget, std::move(region), ::fixy::spawn::reads(tags), wait);
    };
    static_cast<void>(::fixy::with_region<waits::rig::Written>(waits::rig::make_items(), run_loop));
    return 0;
}
