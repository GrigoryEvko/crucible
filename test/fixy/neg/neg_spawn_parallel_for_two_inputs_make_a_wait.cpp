// Negative compile test.  This file must fail to compile.
//
// The body captures nothing.  One input gives the tag of Nondet, and a second one gives a
// tally, and each passes alone.  Together they let part 0 wait for the add of part 1.

#include "../pool_host_rig.h"
#include "../sibling_wait_rig.h"

namespace waits = sibling_wait_rig;

int main() {
    ::fixy::Box<pool_host_rig::Host> const host = pool_host_rig::mint_host();
    ::fixy::FixedArray<waits::Tag, 1> const tags{waits::make_tag()};
    ::fixy::FixedArray<waits::Tally, 1> const tallies{};
    auto const wait = [](auto, auto, auto given, auto counts) noexcept {
        for (waits::Tag const& tag : given)
            for (waits::Tally const& tally : counts)
                waits::add_and_wait(tally, tag, 2);
    };
    auto const run_loop = [&host, &tags, &tallies, wait](auto region) noexcept {
        return ::fixy::spawn::mint_parallel_for<2>(waits::grant_pool(), ::fixy::spawn::independent_parts(*host),
                                                   waits::kBudget, std::move(region),
                                                   ::fixy::spawn::reads(tags, tallies), wait);
    };
    static_cast<void>(::fixy::with_region<waits::rig::Written>(waits::rig::make_items(), run_loop));
    return 0;
}
