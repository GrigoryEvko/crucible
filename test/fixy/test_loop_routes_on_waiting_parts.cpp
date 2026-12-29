// The four parallel loops on waiting parts, with each body and each input of
// loop_routes_rig.h.  Each part gets a thread of its own, for each budget and each
// host.

#include <cstddef>

#include "loop_routes_rig.h"

namespace routes = loop_routes_rig;

int main() {
    auto const make_shards = []() noexcept { return routes::spawn::waiting_parts(); };
    auto const make_ranges = []() noexcept { return routes::spawn::waiting_parts<routes::kParts>(); };
    routes::Count total{0};
    routes::OwnsARef const owner{routes::core::erase_brand(routes::core::to(total))};
    routes::check_shard_routes(make_shards, routes::OwnsNothing{});
    routes::check_shard_routes(make_shards, owner);
    routes::check_range_routes(make_ranges, routes::OwnsNothing{});
    routes::check_range_routes(make_ranges, owner);
    CRUCIBLE_FATAL_INVARIANT(total.load_acquire() == 9 * int{routes::kUnits});
    ::fixy::check::pass(routes::kTestRunner, "test_loop_routes_on_waiting_parts: ALL PASSED\n");
    return 0;
}
