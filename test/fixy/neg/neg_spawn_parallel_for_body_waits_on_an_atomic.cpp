// Negative compile test.  This file must fail to compile.
//
// Shard 0 waits for a word that shard 1 writes.  The budget is small, so the loop would
// run both shards on the calling thread in order, and the wait would never end.  A loop of
// independent parts refuses a body that reaches an object on which it can wait.

#include "../pool_host_rig.h"
#include "../sibling_wait_rig.h"

namespace waits = sibling_wait_rig;

int main() {
    ::fixy::Box<pool_host_rig::Host> const host = pool_host_rig::mint_host();
    waits::Word word{0};
    static_cast<void>(
        ::fixy::with_region<waits::rig::Written>(waits::rig::make_items(), [&host, &word](auto region) noexcept {
            return ::fixy::spawn::mint_parallel_for<2>(
                waits::grant_pool(), ::fixy::spawn::independent_parts(*host), waits::kBudget, std::move(region),
                ::fixy::spawn::reads(),
                [&word](auto, auto place) noexcept { waits::wait_or_signal(place.index().raw() == 0, word); });
        }));
    return 0;
}
