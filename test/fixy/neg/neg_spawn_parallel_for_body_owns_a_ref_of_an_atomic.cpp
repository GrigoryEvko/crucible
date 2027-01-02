// Negative compile test.  This file must fail to compile.
//
// The body of the shards owns a Ref by value, and the Ref names the word that shard 0
// waits for.  The gate of independent parts reads the targets of the borrows of a capture,
// so a Ref does not hide the word.

#include <foundation/core/Ref.h>

#include "../pool_host_rig.h"
#include "../sibling_wait_rig.h"

namespace waits = sibling_wait_rig;

int main() {
    ::fixy::Box<pool_host_rig::Host> const host = pool_host_rig::mint_host();
    waits::Word word{0};
    auto const signal = waits::core::erase_brand(waits::core::to(word));
    static_cast<void>(
        ::fixy::with_region<waits::rig::Written>(waits::rig::make_items(), [&host, signal](auto region) noexcept {
            return ::fixy::spawn::mint_parallel_for<2>(
                waits::grant_pool(), ::fixy::spawn::independent_parts(*host), waits::kBudget, std::move(region),
                ::fixy::spawn::reads(),
                [signal](auto, auto place) noexcept { waits::wait_or_signal(place.index().raw() == 0, *signal); });
        }));
    return 0;
}
