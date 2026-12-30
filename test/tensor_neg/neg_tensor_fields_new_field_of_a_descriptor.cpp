// Negative compile test.  This file must fail to compile.
//
// fields_of pairs the fields of a TensorMeta with the fields of an UncheckedTensorMeta by
// name (crucible/TensorFields.h).  WiderMeta has the fields of a descriptor and one more, as
// after an edit that forgets the fields at the border.  The store, a trace file and the C
// entry would drop the new field.
//
// Expected diagnostic: the field is_sparse has no partner.

#include <crucible/TensorFields.h>

struct WiderMeta {
    crucible::TensorDimArray sizes{};
    crucible::TensorDimArray strides{};
    crucible::TensorRank ndim{};
    crucible::ScalarType dtype = crucible::ScalarType::Undefined;
    crucible::DeviceType device_type = crucible::DeviceType::CPU;
    int8_t device_idx = -1;
    crucible::Layout layout = crucible::Layout::Strided;
    bool requires_grad = false;
    crucible::TensorFlags flags{};
    uint8_t output_nr = 0;
    int64_t storage_offset = 0;
    uint32_t version = 0;
    uint64_t storage_nbytes = 0;
    crucible::GradFnHash grad_fn_hash{};
    bool is_sparse = false;
};

int main() {
    using Rule = crucible::TensorMetaWords<::foundation::core::LeftOut<^^crucible::UncheckedTensorMeta::pad0>>;
    WiderMeta const meta{};
    return ::foundation::core::gather_fields<crucible::UncheckedTensorMeta, Rule>(meta).ndim;
}
