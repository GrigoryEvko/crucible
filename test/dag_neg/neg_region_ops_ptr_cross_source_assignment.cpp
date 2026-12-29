// Negative compile test.  This file must fail to compile.
//
// A `Tagged<const TraceEntry*, source::Arena>` does not convert to the type
// `Tagged<const TraceEntry*, source::RegionOps>` of a pointer to the ops of a
// region.  The two wrap the same pointer type, but the tag makes them
// distinct types, and no retag edge joins Arena to RegionOps.  An arena
// pointer is freed at arena reset, and a pointer to the ops of a region must
// name a region that a lease of the table of the foreground holds.
//
// Companion: neg_region_ops_ptr_raw_assignment.cpp refuses an untagged
// pointer.

#include <fixy/Tagged.h>
#include <fixy/Tags.h>

namespace crucible {
struct FakeTraceEntry {
    int dummy = 0;
};
}  // namespace crucible

int main() {
    using RegionOpsPtr = ::fixy::Tagged<const crucible::FakeTraceEntry*, ::fixy::tags::source::RegionOps>;

    const crucible::FakeTraceEntry entry{};
    auto arena_tagged = ::fixy::mint_tagged<::fixy::tags::source::Arena>(&entry);

    RegionOpsPtr field = arena_tagged;
    (void)field;
    return 0;
}
