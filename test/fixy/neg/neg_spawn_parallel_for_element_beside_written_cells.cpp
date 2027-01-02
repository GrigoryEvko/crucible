// Negative compile test.  This file must fail to compile.
//
// Each shard writes the word inside its own element, and shard 0 waits for the word that
// its element names as const.  That name can lead to the element of shard 1.  The loop can
// run shard 0 first on one thread, and then the wait never ends.

#include "../pool_host_rig.h"
#include "../sibling_wait_rig.h"

namespace waits = sibling_wait_rig;

int main() {
    ::fixy::Box<pool_host_rig::Host> const host = pool_host_rig::mint_host();
    waits::NamedWord word{};
    auto const wait = [](auto shard, auto place) noexcept {
        for (waits::OwnWordAndName& element : shard) {
            element.own.store_release(1);
            while (place.index().raw() == 0 && element.peer->raised.load_acquire() == 0)
                CRUCIBLE_SPIN_PAUSE;
        }
    };
    auto const run_loop = [&host, wait](auto region) noexcept {
        return ::fixy::spawn::mint_parallel_for<2>(waits::grant_pool(), ::fixy::spawn::independent_parts(*host),
                                                   waits::kBudget, std::move(region), ::fixy::spawn::reads(), wait);
    };
    static_cast<void>(
        ::fixy::with_region<waits::rig::Written>(waits::make_named<waits::OwnWordAndName>(word), run_loop));
    return 0;
}
