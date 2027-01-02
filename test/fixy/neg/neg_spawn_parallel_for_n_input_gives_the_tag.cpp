// Negative compile test.  This file must fail to compile.
//
// The body captures the host of the loop, which passes with no tag of Nondet.  The input
// gives it the tag, so a shard can wait for a steal that only a later shard makes.

#include "../pool_host_rig.h"
#include "../sibling_wait_rig.h"

namespace waits = sibling_wait_rig;

int main() {
    ::fixy::Box<pool_host_rig::Host> const host = pool_host_rig::mint_host();
    ::fixy::FixedArray<waits::Tag, 1> const tags{waits::make_tag()};
    auto const wait = [&seats = *host](auto, auto, auto run) noexcept {
        for (waits::Tag const& tag : run) {
            while (seats.count_steals(tag) == 0) {
                CRUCIBLE_SPIN_PAUSE;
            }
        }
    };
    auto const run_loop = [&host, &tags, wait](auto region) noexcept {
        return ::fixy::spawn::mint_parallel_for_n(waits::grant_pool(), ::fixy::spawn::independent_parts(*host),
                                                  waits::kBudget, std::move(region), ::fixy::spawn::ShardCount{2},
                                                  ::fixy::spawn::reads(tags), wait);
    };
    static_cast<void>(::fixy::with_region<waits::rig::Written>(waits::rig::make_items(), run_loop));
    return 0;
}
