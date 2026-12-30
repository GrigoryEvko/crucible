// Negative compile test.  This file must fail to compile.
//
// The loader binds each field of an op record of the trace file (decode_trace_op_ of
// crucible/TraceLoader.h).  A person gives the record the field autocast in place of a pad
// byte, and the size of the record stays.  A loader that reads each field by its offset
// would lose the value in silence.
//
// Expected diagnostic: the binding has a name less than the record has fields.

#include <crucible/TraceLoader.h>

#include <cstddef>
#include <cstdint>

struct[[= ::fixy::derive_protocol{}]] WiderOpRecord {
    crucible::SchemaHash schema_hash;
    crucible::ShapeHash shape_hash;
    crucible::ScopeHash scope_hash;
    crucible::CallsiteHash callsite_hash;
    ::fixy::FixedArray<int64_t, 5> scalar_values{};
    uint16_t num_inputs = 0;
    uint16_t num_outputs = 0;
    uint16_t num_scalars = 0;
    uint8_t grad_enabled = 0;
    uint8_t inference_mode = 0;
    crucible::OpDepth depth{};
    uint16_t scalar_types = 0;
    uint8_t data_slots = 0;
    uint8_t autocast = 0;
    [[= ::fixy::pad_part{}]] ::fixy::FixedArray<uint8_t, 2> pad{};
};

int main() {
    static_assert(sizeof(WiderOpRecord) == sizeof(crucible::TraceOpRecord));
    const ::fixy::FixedArray<std::byte, sizeof(WiderOpRecord)> bytes{};
    uint32_t meta_cursor = 0;
    return crucible::detail::decode_trace_op_<WiderOpRecord>(bytes.view(), 0, 0, meta_cursor).is_ok() ? 0 : 1;
}
