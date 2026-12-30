// Negative compile test.  This file must fail to compile.
//
// The writer of a region and the fold of the content hash bind each array of an op by a
// name (TraceEntry::run_indexes of crucible/MerkleDag.h).  This binding leaves out the sources
// of the outputs, as a binding from before an edit that adds an array.  The store would
// drop the array from each region, and two regions that differ in it would have one hash.
//
// Expected diagnostic: seven names for a record of eight parts.

#include <crucible/MerkleDag.h>

int main() {
    crucible::TraceEntry const op{};
    auto const [output_slot_ids, input_slot_ids, input_sources, input_metas, output_metas, scalars, tail] =
        crucible::TraceEntry::run_indexes();
    return static_cast<int>(op.run(tail).size());
}
