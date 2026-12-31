// Negative compile test.  This file must fail to compile.
//
// The content hash of a region answers for each field of an op: the field is in OpHashFacts, or
// a list names it with the reason (crucible/MerkleDag.h).  WiderOp has the fields that the hash
// reads and one more, as after an edit that adds a fact of an op and forgets the hash.  Two
// programs that differ only in the new field would have one hash.
//
// Expected diagnostic: the field rounding_mode has no partner.

#include <crucible/MerkleDag.h>

#include <cstdint>

struct WiderOp {
    crucible::SchemaHash schema_hash{};
    crucible::ShapeHash shape_hash{};
    crucible::OpDepth depth{};
    crucible::ScalarSlotKinds scalar_kinds{};
    crucible::ScopeHash scope_hash{};
    uint8_t rounding_mode = 0;
};

struct WiderOpRule {
    using left_out = ::foundation::core::LeftOut<^^WiderOp::scope_hash>;
};

static_assert(::foundation::core::pairs_each_field<crucible::OpHashFacts, WiderOpRule, WiderOp>());

int main() { return 0; }
