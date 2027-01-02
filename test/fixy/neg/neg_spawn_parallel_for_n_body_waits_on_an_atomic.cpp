// Negative compile test.  This file must fail to compile.
//
// Shard 0 of a loop of a count at run time waits for a word that a later shard writes.  One
// thread can run both shards of independent parts, so the loop refuses the body.

#include "../pool_host_rig.h"
#include "../sibling_wait_rig.h"

namespace waits = sibling_wait_rig;

int main() {
    ::fixy::Box<pool_host_rig::Host> const host = pool_host_rig::mint_host();
    waits::Word word{0};
    static_cast<void>(
        ::fixy::with_region<waits::rig::Written>(waits::rig::make_items(), [&host, &word](auto region) noexcept {
            return ::fixy::spawn::mint_parallel_for_n(
                waits::grant_pool(), ::fixy::spawn::independent_parts(*host), waits::kBudget, std::move(region),
                ::fixy::spawn::ShardCount{2}, ::fixy::spawn::reads(),
                [&word](auto, auto spot) noexcept { waits::wait_or_signal(spot.index() == 0, word); });
        }));
    return 0;
}
