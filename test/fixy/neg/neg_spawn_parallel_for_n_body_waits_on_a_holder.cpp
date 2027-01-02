// Negative compile test.  This file must fail to compile.
//
// The captured object is a plain class, and the word that shard 0 waits for is a member of
// it.  The gate of independent parts reads the parts of a capture at each depth, so a holder
// does not hide the word.

#include "../pool_host_rig.h"
#include "../sibling_wait_rig.h"

namespace waits = sibling_wait_rig;

int main() {
    ::fixy::Box<pool_host_rig::Host> const host = pool_host_rig::mint_host();
    waits::Signals signals{};
    static_cast<void>(
        ::fixy::with_region<waits::rig::Written>(waits::rig::make_items(), [&host, &signals](auto region) noexcept {
            return ::fixy::spawn::mint_parallel_for_n(
                waits::grant_pool(), ::fixy::spawn::independent_parts(*host), waits::kBudget, std::move(region),
                ::fixy::spawn::ShardCount{2}, ::fixy::spawn::reads(),
                [&signals](auto, auto spot) noexcept { waits::wait_or_signal(spot.index() == 0, signals.started); });
        }));
    return 0;
}
