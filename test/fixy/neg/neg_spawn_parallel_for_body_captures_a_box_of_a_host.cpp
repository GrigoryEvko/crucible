// Negative compile test.  This file must fail to compile.
//
// The body runs a loop of its own on the host, and it captures the Box of the host in place
// of the host.  The Box is no object that two threads can use.  The refusal names the
// capture that is right.

#include "../pool_host_rig.h"
#include "../sibling_wait_rig.h"

namespace waits = sibling_wait_rig;

int main() {
    ::fixy::Box<pool_host_rig::Host> const host = pool_host_rig::mint_host();
    auto const run_loop = [&host](auto region) noexcept {
        return ::fixy::spawn::mint_parallel_for<2>(
            waits::grant_pool(), ::fixy::spawn::independent_parts(*host), waits::kBudget, std::move(region),
            ::fixy::spawn::reads(), [&host](auto, auto) noexcept {
                static_cast<void>(
                    host->run(waits::grant_pool(), [](pool_host_rig::Host::Worker&) noexcept { return true; }));
            });
    };
    static_cast<void>(::fixy::with_region<waits::rig::Written>(waits::rig::make_items(), run_loop));
    return 0;
}
