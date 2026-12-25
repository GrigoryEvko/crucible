// The cut loop and the grain loop on the independent parts of a host, with each body
// and each input of loop_routes_rig.h.  On a host of more than one CPU, the ranges run
// as one call of the pool, where the calling thread or a seat takes each range.

#include <cstddef>

#include "loop_routes_rig.h"
#include "pool_host_rig.h"

namespace routes = loop_routes_rig;

int main() {
    // The rule reads the facts of this host for the large budget.
    static_cast<void>(
        routes::cc::ParallelismRule::load_host_facts(::fixy::InitLoadCtx{routes::rig::eff::testing::init()}));
    ::fixy::Box<pool_host_rig::Host> const host = pool_host_rig::mint_host();
    auto const make_parts = [&host]() noexcept { return routes::spawn::independent_parts(*host); };
    routes::Count total{0};
    routes::check_range_routes(make_parts, routes::OwnsNothing{});
    routes::check_range_routes(make_parts, routes::OwnsARef{routes::core::erase_brand(routes::core::to(total))});
    CRUCIBLE_FATAL_INVARIANT(total.load_acquire() == 5 * int{routes::kUnits});
    ::fixy::check::pass(routes::kTestRunner, "test_loop_routes_ranges_on_a_host: ALL PASSED\n");
    return 0;
}
