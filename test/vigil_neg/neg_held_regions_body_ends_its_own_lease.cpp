// Negative-compile test.  This file must fail to compile.
//
// A body of with_region captures the table by a mutable reference, ends the
// lease of the region that it reads, and then reads the region.  After the end,
// the sweep of the region store can free the region while the body reads it.
// The store gate of the body refuses a body that captures the table by a
// mutable reference, so no body of the table changes a lease.

#include <crucible/HeldRegions.h>

#include <cstdint>

namespace {

[[maybe_unused]] uint32_t read_after_the_end(crucible::HeldRegions& held, crucible::HeldRegions::Holder& holder) {
    return held
        .with_region(holder,
                     [&held, &holder](crucible::RegionNode const& region) noexcept {
                         held.drop(holder);
                         return region.num_ops();
                     })
        .value_or(0);
}

}  // namespace

int main() { return 0; }
