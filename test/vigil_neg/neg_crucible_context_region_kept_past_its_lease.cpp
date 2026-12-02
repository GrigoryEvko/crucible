// Negative-compile test.  This file must fail to compile.
//
// A caller keeps the link of the region that a context replays past the end of
// the lease of its guard.  After the end, the sweep of the region store can
// free the region, and a read through the link reads freed memory.  The context
// lends its region only to the body of with_active_region, and no door of it
// gives a link.

#include <crucible/CrucibleContext.h>

#include <cstdint>
#include <utility>

namespace {

[[maybe_unused]] uint32_t read_past_the_lease(crucible::CrucibleContext& context) {
    crucible::ConstRegionLink link = context.active_region();
    context.deactivate();
    return std::move(link).expect("the context replayed a region")->num_ops();
}

}  // namespace

int main() { return 0; }
