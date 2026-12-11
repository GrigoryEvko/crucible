// Negative-compile test.  This file must fail to compile.
//
// Each reader of the record path takes the proof of a supported kind, such as
// fill_zeroed_meta of record_kernel.h.  A raw tensor of PyTorch, which can be
// of a kind whose accessors throw, finds no conversion to the proof.

#include "../../vessel/torch/tensor_kind.h"

#include <foundation/Quarantine.h>

CRUCIBLE_I_KNOW_WHAT_IM_DOING("ABI[rank]: the fixture holds a tensor of PyTorch")
namespace {

// A reader of the record path: it takes the proof.
[[nodiscard]] uint8_t rank_of(crucible::vessel::SupportedTensor const& supported) noexcept { return supported.rank(); }

}  // namespace

int main() {
    const at::Tensor tensor{};
    return rank_of(tensor);
}
CRUCIBLE_END_I_KNOW_WHAT_IM_DOING
