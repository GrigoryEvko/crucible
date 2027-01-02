// Negative compile test.  This file must fail to compile.
//
// The body captures nothing.  The flags enter through reads(), and part 0 waits for the
// word of a flag that part 1 raises after it.  The gate reads the elements of each input.

#include "../pool_host_rig.h"
#include "../sibling_wait_rig.h"

namespace waits = sibling_wait_rig;

int main() {
    ::fixy::Box<pool_host_rig::Host> const host = pool_host_rig::mint_host();
    ::fixy::HeapArray<waits::Flag> const flags = waits::make_flags();
    auto const wait = [](auto, auto place, auto run) noexcept {
        for (waits::Flag const& flag : run)
            waits::wait_or_signal(place.index().raw() == 0, flag.raised);
    };
    auto const run_loop = [&host, &flags, wait](auto region) noexcept {
        return ::fixy::spawn::mint_parallel_for<2>(waits::grant_pool(), ::fixy::spawn::independent_parts(*host),
                                                   waits::kBudget, std::move(region), ::fixy::spawn::reads(flags),
                                                   wait);
    };
    static_cast<void>(::fixy::with_region<waits::rig::Written>(waits::rig::make_items(), run_loop));
    return 0;
}
