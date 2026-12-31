#pragma once

// The facts of an op of a region that come from its ring entry and its hashes alone.  The trace
// build writes them into the op of the region.  The compare of an iteration with the last built
// region writes them into an op of its own, and it compares the two (crucible/RegionBase.h).  So a
// fact that a person adds here is in the region and in the compare.
//
// The row of the kernel table, the arrays and the counts are not here.  The build gives the row
// from the schema.  The arrays need the arena of the region.

#include <crucible/MerkleDag.h>
#include <crucible/OpFlags.h>
#include <crucible/TraceRing.h>
#include <crucible/Types.h>
#include <foundation/Platform.h>

namespace crucible {

// The hashes and the depth of an op, which the trace ring holds beside its entry.
struct EntryPlace {
    ScopeHash scope_hash{};
    CallsiteHash callsite_hash{};
    OpDepth depth{};
};

// Complexity: O(1).
CRUCIBLE_INLINE void write_entry_facts(TraceEntry& op, TraceRing::Entry const& entry,
                                       EntryPlace const& place) noexcept {
    op.schema_hash = entry.schema_hash;
    op.shape_hash = entry.shape_hash;
    op.scope_hash = place.scope_hash;
    op.callsite_hash = place.callsite_hash;
    op.depth = place.depth;
    op.grad_enabled = entry.op_flags.is_grad_enabled();
    // The flag bits are ground truth captured at the dispatch site from the schema, thread-local
    // state and dispatch keys, not reconstructed here by heuristic.
    op.flags = StoredOpFlags::of(entry.op_flags);
    // The tags and the data slots of the scalars of the entry.
    op.scalar_kinds = entry.scalar_kinds();
}

}  // namespace crucible
