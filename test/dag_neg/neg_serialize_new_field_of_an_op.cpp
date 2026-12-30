// Negative compile test.  This file must fail to compile.
//
// The writer of a region pairs the fields of an op with the fields of its record on disk
// (op_record_of of crucible/Serialize.h).  WiderOp has the fields of TraceEntry and one
// more, as after an edit that forgets the record.  The store would drop the new field
// from each region, and a load would give its first value.
//
// Expected diagnostic: the field is_view_op has no partner.

#include <crucible/Serialize.h>

struct WiderOp {
    crucible::SchemaHash schema_hash;
    crucible::ShapeHash shape_hash;
    crucible::ScopeHash scope_hash;
    crucible::CallsiteHash callsite_hash;
    bool grad_enabled = false;
    crucible::StoredOpFlags flags{};
    crucible::CKernelId kernel_id = crucible::CKernelId::OPAQUE;
    crucible::OpDepth depth{};
    crucible::ScalarSlotKinds scalar_kinds{};
    bool is_view_op = false;
};

int main() {
    using crucible::detail_ser::OpCounts;
    using crucible::detail_ser::OpRecord;
    using crucible::detail_ser::OpToRecordRule;
    WiderOp const op{};
    OpCounts const counts{};
    return ::foundation::core::gather_fields<OpRecord, OpToRecordRule>(op, counts).num_inputs;
}
