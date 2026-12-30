// Negative compile test.  This file must fail to compile.
//
// decode_ffi_meta pairs the fields of a record of a C caller with the fields of a
// descriptor by name (vessel/torch/vessel_api_typed.h).  WiderRecord has the fields of
// CrucibleMeta and one more, as after an edit of the C header alone.  The entry would drop
// what the caller wrote there.
//
// Expected diagnostic: the field is_sparse has no partner.

#include "../../vessel/torch/vessel_api_typed.h"

struct WiderRecord {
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
    WiderRecord const record{};
    crucible::UncheckedTensorMeta fields{};
    return ::foundation::core::scatter_fields<crucible::vessel::RecordToFields>(record, fields) ? 0 : 1;
}
