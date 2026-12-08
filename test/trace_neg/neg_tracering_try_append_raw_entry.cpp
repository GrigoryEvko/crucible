// Negative-compile test.  This file must fail to compile.
//
// The append door of the ring takes an entry that passed the trust ladder
// (TraceRing::ValidatedEntry).  A raw entry skips the ladder, so the build of
// a trace would read an entry that the ladder refuses.  The twin of the door
// refuses a raw entry with its reason.
//
// Expected diagnostic: the deleted twin of try_append, with its reason.

#include <crucible/TraceRing.h>

#include "ring_ends.h"

int main() {
    crucible::TraceRing::Entry raw{};
    crucible::test::with_ring_producer(
        [raw](crucible::TraceRing::Producer& ring) noexcept { (void)crucible::TraceRing::try_append(ring, raw); });
    return 0;
}
