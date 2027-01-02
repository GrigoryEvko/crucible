// Negative compile test.  This file must fail to compile.
//
// Each shard writes the word inside its own element, and shard 0 waits for a word that the
// body captures as const.  That word can be the one of the element of shard 1.  The loop can
// run shard 0 first on one thread, and then the wait never ends.  No type tells that the
// two words differ, so the loop refuses the pair.

#include "../pool_host_rig.h"
#include "../sibling_wait_rig.h"

namespace waits = sibling_wait_rig;

int main() {
    ::fixy::Box<pool_host_rig::Host> const host = pool_host_rig::mint_host();
    waits::Signals signals{};
    auto const wait = [&signals = std::as_const(signals)](auto shard, auto place) noexcept {
        for (waits::Signals& own : shard)
            own.started.store_release(1);
        while (place.index().raw() == 0 && signals.started.load_acquire() == 0)
            CRUCIBLE_SPIN_PAUSE;
    };
    auto const run_loop = [&host, wait](auto region) noexcept {
        return ::fixy::spawn::mint_parallel_for<2>(waits::grant_pool(), ::fixy::spawn::independent_parts(*host),
                                                   waits::kBudget, std::move(region), ::fixy::spawn::reads(), wait);
    };
    static_cast<void>(::fixy::with_region<waits::rig::Written>(waits::make_signals(), run_loop));
    return 0;
}
