// Negative compile test.  This file must fail to compile.
//
// Shard 0 waits for a word of a member class of a class family, and shard 1 writes it.  The
// body borrows only the base of the family, which holds no word.  The doors of the family
// give the member class back, so a loop of independent parts refuses the base too.

#include "../class_family_rig.h"
#include "../pool_host_rig.h"
#include "../sibling_wait_rig.h"

namespace family = class_family_rig;
namespace waits = sibling_wait_rig;

int main() {
    auto const run_both_shards = [](family::Shape<family::Flagged> const& shape) noexcept {
        ::fixy::Box<pool_host_rig::Host> const host = pool_host_rig::mint_host();
        static_cast<void>(
            ::fixy::with_region<waits::rig::Written>(waits::rig::make_items(), [&host, &shape](auto region) noexcept {
                return ::fixy::spawn::mint_parallel_for<2>(
                    waits::grant_pool(), ::fixy::spawn::independent_parts(*host), waits::kBudget, std::move(region),
                    ::fixy::spawn::reads(), [&shape](auto, auto place) noexcept {
                        waits::wait_or_signal(place.index().raw() == 0,
                                              ::foundation::core::expect_member<family::Flagged>(shape)->started);
                    });
            }));
    };
    static_cast<void>(run_both_shards);
    return 0;
}
