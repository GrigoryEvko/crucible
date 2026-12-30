// Negative compile test.  This file must fail to compile.
//
// The reader of a region gives each field of the record of an op to the op or to its
// counts (crucible/Serialize.h).  WiderRecord has one field more than OpRecord, as after
// an edit that forgets the op.  The load would read the field and drop it.
//
// Expected diagnostic: the field num_attributes has no partner.

#include <crucible/Serialize.h>

struct WiderRecord {
    crucible::SchemaHash schema_hash;
    crucible::ShapeHash shape_hash;
    crucible::ScopeHash scope_hash;
    crucible::CallsiteHash callsite_hash;
    uint16_t num_inputs = 0;
    uint16_t num_outputs = 0;
    uint16_t num_scalar_args = 0;
    uint16_t num_attributes = 0;
    bool grad_enabled = false;
    uint8_t flags = 0;
    crucible::CKernelId kernel_id = crucible::CKernelId::OPAQUE;
    crucible::OpDepth depth{};
    uint16_t scalar_kinds = 0;
};

int main() {
    using crucible::detail_ser::OpCounts;
    using crucible::detail_ser::OpFromRecordRule;
    crucible::TraceEntry op{};
    OpCounts counts{};
    WiderRecord const record{};
    return ::foundation::core::scatter_fields<OpFromRecordRule>(record, op, counts) ? 0 : 1;
}
