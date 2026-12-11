// Negative-compile test.  This file must fail to compile.
//
// Only mint_supported_tensor makes the proof that the record path can read a
// tensor, after the classifier gave the tensor a supported kind.  A caller
// that names a kind itself finds the constructor private.

#include "../../vessel/torch/tensor_kind.h"

#include <foundation/Quarantine.h>

CRUCIBLE_I_KNOW_WHAT_IM_DOING("ABI[holds-tensor-pytorch]: the fixture holds a tensor of PyTorch")
int main() {
    const at::Tensor tensor{};
    const crucible::vessel::SupportedTensor claimed{tensor, crucible::vessel::TensorKind::Dense, false};
    return claimed.is_defined() ? 0 : 1;
}
CRUCIBLE_END_I_KNOW_WHAT_IM_DOING
