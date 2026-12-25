// The four parallel loops on waiting parts, with each body and each input of
// loop_routes_rig.h.  Each part gets a thread of its own, for each budget and each
// host.

#include <cstddef>
#include <cstdint>

#include "loop_routes_rig.h"

namespace routes = loop_routes_rig;

int main() {
    auto const make_parts = []() noexcept {
        return routes::spawn::waiting_parts(routes::cc::RangeCount{std::uint32_t{routes::kParts}});
    };
    routes::Count total{0};
    routes::OwnsARef const owner{routes::core::erase_brand(routes::core::to(total))};
    routes::check_shard_routes(make_parts, routes::OwnsNothing{});
    routes::check_shard_routes(make_parts, owner);
    routes::check_range_routes(make_parts, routes::OwnsNothing{});
    routes::check_range_routes(make_parts, owner);
    CRUCIBLE_FATAL_INVARIANT(total.load_acquire() == 9 * int{routes::kUnits});
    ::fixy::check::pass(routes::kTestRunner, "test_loop_routes_on_waiting_parts: ALL PASSED\n");
    return 0;
}
