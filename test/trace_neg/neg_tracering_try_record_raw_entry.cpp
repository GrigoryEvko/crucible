// Negative-compile test.  This file must fail to compile.
//
// The record door of the ring (try_record of crucible/ValidatedOp.h) takes a
// ValidatedOp: an entry that passed the trust ladder, with records whose count
// agrees with the entry.  A raw entry skips the ladder, so no record door
// takes it.
//
// Expected diagnostic: try_record takes no raw entry.

#include <crucible/TraceRing.h>
#include <crucible/ValidatedOp.h>

#include "ring_ends.h"

int main() {
    crucible::TraceRing::Entry raw{};
    crucible::test::with_ring_producer([raw](crucible::TraceRing::Producer& ring) noexcept {
        crucible::test::with_log_producer([raw, &ring](crucible::MetaLog::Producer& log) noexcept {
            (void)crucible::try_record(ring, log, raw, crucible::ScopeHash{}, crucible::CallsiteHash{},
                                       crucible::OpDepth{});
        });
    });
    return 0;
}
