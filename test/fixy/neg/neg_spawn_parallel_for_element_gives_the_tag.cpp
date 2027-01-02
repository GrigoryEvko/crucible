// Negative compile test.  This file must fail to compile.
//
// Each element that a shard writes holds the tag of Nondet, and the body captures a tally.
// The shard takes the tag from its own element and waits at the tally for the other shard.

#include "../pool_host_rig.h"
#include "../sibling_wait_rig.h"

namespace waits = sibling_wait_rig;

int main() {
    ::fixy::Box<pool_host_rig::Host> const host = pool_host_rig::mint_host();
    waits::Tally const tally{};
    auto const wait = [&tally](auto shard, auto) noexcept {
        for (waits::Tagged& element : shard)
            waits::add_and_wait(tally, element.tag, 2);
    };
    auto const run_loop = [&host, wait](auto region) noexcept {
        return ::fixy::spawn::mint_parallel_for<2>(waits::grant_pool(), ::fixy::spawn::independent_parts(*host),
                                                   waits::kBudget, std::move(region), ::fixy::spawn::reads(), wait);
    };
    static_cast<void>(::fixy::with_region<waits::rig::Written>(waits::make_tagged(2), run_loop));
    return 0;
}
