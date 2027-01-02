#pragma once

// The check of one op for a test whose host has memory for the detector.

#include <crucible/IterationDetector.h>
#include <crucible/Types.h>

#include <foundation/effects/Effect.h>

namespace crucible::test {

// Gives an op to the detector, and tells whether the op completes an iteration
// (IterationDetector::check).  A refusal of the heap ends the test.
[[nodiscard]] inline bool check_op(IterationDetector& detector, SchemaHash schema_hash,
                                   ShapeHash shape_hash = ShapeHash{}) {
    return detector.check(::foundation::effects::testing::test().alloc, schema_hash, shape_hash)
        .expect("the host has memory for the history of the detector");
}

}  // namespace crucible::test
