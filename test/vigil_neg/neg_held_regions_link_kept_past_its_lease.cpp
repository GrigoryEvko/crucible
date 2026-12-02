// Negative-compile test.  This file must fail to compile.
//
// A caller keeps the link of the region of a lease past the end of that lease.
// After the end, the sweep of the region store can free the region, and a read
// through the link reads freed memory.  The table lends the region only to the
// body of with_region, and no public door of it gives a link.

#include <crucible/HeldRegions.h>

#include <cstdint>
#include <utility>

namespace {

[[maybe_unused]] uint32_t read_past_the_lease(crucible::HeldRegions& held, crucible::HeldRegions::Holder& holder) {
    crucible::ConstRegionLink link = held.region_of(holder);
    held.drop(holder);
    return std::move(link).expect("the holder held a lease")->num_ops();
}

}  // namespace

int main() { return 0; }
