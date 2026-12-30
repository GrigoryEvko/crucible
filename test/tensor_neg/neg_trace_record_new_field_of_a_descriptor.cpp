// Negative compile test.  This file must fail to compile.
//
// encode_trace_meta pairs the fields of a descriptor with the fields of its record in a
// trace file by name (crucible/TraceLoader.h).  WiderFields has one field more than
// UncheckedTensorMeta, as after an edit that forgets the record.  Each trace file would
// drop the new field, and a load would give its first value.
//
// Expected diagnostic: the field is_sparse has no partner.

#include <crucible/TraceLoader.h>

struct WiderFields {
    ::fixy::FixedArray<int64_t, crucible::kMaxTensorNDim> sizes{};
    ::fixy::FixedArray<int64_t, crucible::kMaxTensorNDim> strides{};
    uint8_t ndim = 0;
    int8_t dtype = 0;
    int8_t device_type = 0;
    int8_t device_idx = 0;
    int8_t layout = 0;
    uint8_t requires_grad = 0;
    uint8_t flags = 0;
    uint8_t output_nr = 0;
    int64_t storage_offset = 0;
    uint32_t version = 0;
    uint64_t storage_nbytes = 0;
    uint64_t grad_fn_hash = 0;
    uint8_t is_sparse = 0;
};

int main() {
    WiderFields const fields{};
    return ::foundation::core::gather_fields<crucible::TraceMetaRecord, crucible::TraceMetaRule>(
               fields, crucible::TraceMetaProcessWords{})
        .ndim;
}
