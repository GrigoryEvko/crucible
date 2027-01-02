// Negative compile test.  This file must fail to compile.
//
// An independent part can add to a tally, because an add shows nothing.  This body also
// holds the tag of Nondet, so it reads the tally and waits there for the adds of the other
// part.  The gate passes the tally only for a body with no such tag.

#include "../pool_host_rig.h"
#include "../sibling_wait_rig.h"

#include <foundation/Sharded.h>

namespace waits = sibling_wait_rig;

int main() {
    ::fixy::Box<pool_host_rig::Host> const host = pool_host_rig::mint_host();
    ::foundation::ShardedTally const tally{};
    auto const nondet = waits::rig::eff::testing::test().nondet;
    auto const add_and_wait = [&tally, nondet](auto shard, auto) noexcept {
        tally.add(shard.size());
        while (tally.read(nondet) < 64) {
            CRUCIBLE_SPIN_PAUSE;
        }
    };
    auto const run_loop = [&host, add_and_wait](auto region) noexcept {
        return ::fixy::spawn::mint_parallel_for<2>(waits::grant_pool(), ::fixy::spawn::independent_parts(*host),
                                                   waits::kBudget, std::move(region), ::fixy::spawn::reads(),
                                                   add_and_wait);
    };
    static_cast<void>(::fixy::with_region<waits::rig::Written>(waits::rig::make_items(), run_loop));
    return 0;
}
