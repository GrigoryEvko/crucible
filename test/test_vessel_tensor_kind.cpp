// The kinds of the tensors of PyTorch that the record path reads
// (vessel/torch/tensor_kind.h).
//
// Each plain tensor of this build classifies as Dense: a float, an integer and
// a bool tensor, a view, an expanded tensor, a conjugate and a negative view,
// a tensor under no_grad, one that requires a gradient and one of no element.
// The allowlist of the functionality keys holds each key that such a tensor
// carries in this build, such as the autocast key of its backend, so a key
// that the list misses fails here and does not refuse each op in silence.
//
// The other kinds that C++ can make classify as their refusal: an inference
// tensor is DenseInference, a wrapped number is WrappedNumber, and a meta, a
// sparse, a compressed sparse, a quantized, a nested, a zero and a
// copy-on-write tensor are each refused with their own kind.  A tensor with the
// key of the CPU over a storage of the meta device is refused as Meta.  The mint
// gives a proof only for a supported kind.

#include "../vessel/torch/tensor_kind.h"

#include <fixy/Core.h>
#include <fixy/Ctx.h>
#include <fixy/check/Check.h>
#include <foundation/Quarantine.h>
#include <foundation/effects/Effect.h>

#include <ATen/ATen.h>
#include <ATen/NestedTensorImpl.h>
#include <c10/core/GradMode.h>
#include <c10/core/InferenceMode.h>

namespace {

using crucible::vessel::TensorKind;

// The context of the test, which each check of the Check family takes.
constexpr ::fixy::TestRunnerCtx kTest{::foundation::effects::testing::test()};

CRUCIBLE_I_KNOW_WHAT_IM_DOING("ABI[builds-tensors-pytorch]: the test builds tensors of PyTorch through the C++ API of ATen")

// The kind that the classifier gives to the tensor.
[[nodiscard]] TensorKind kind_of(at::Tensor const& tensor) noexcept {
    return crucible::vessel::classify_tensor(*tensor.unsafeGetTensorImpl());
}

// True when the mint gives a proof for the tensor and the proof holds the kind.
[[nodiscard]] bool is_minted_as(at::Tensor const& tensor, TensorKind kind) noexcept {
    const auto minted = crucible::vessel::mint_supported_tensor(tensor);
    return minted.is_ok_and(
        [kind](crucible::vessel::SupportedTensor const& supported) noexcept { return supported.kind() == kind; });
}

// True when the mint refuses the tensor with the kind.
[[nodiscard]] bool is_refused_as(at::Tensor const& tensor, TensorKind kind) noexcept {
    const auto minted = crucible::vessel::mint_supported_tensor(tensor);
    return minted.is_err_and([kind](TensorKind refused) noexcept { return refused == kind; });
}

void test_each_plain_tensor_is_dense() {
    const at::Tensor floats = at::randn({4, 3});
    const at::Tensor complex_values = at::randn({3}, at::kComplexFloat);
    const ::fixy::FixedArray<at::Tensor, 9> plain{
        floats,
        at::arange(6),
        at::ones({2}, at::kBool),
        floats.slice(0, 1),
        at::randn({3, 1}).expand({3, 4}),
        complex_values.conj(),
        at::_neg_view(at::randn({3})),
        at::randn({3}).set_requires_grad(true),
        at::empty({0, 3}),
    };
    for (at::Tensor const& tensor : plain) {
        CRUCIBLE_TEST_ASSERT(kTest, kind_of(tensor) == TensorKind::Dense);
        CRUCIBLE_TEST_ASSERT(kTest, is_minted_as(tensor, TensorKind::Dense));
    }
    {
        const at::NoGradGuard no_grad{};
        const at::Tensor made_under_no_grad = at::randn({3});
        CRUCIBLE_TEST_ASSERT(kTest, kind_of(made_under_no_grad) == TensorKind::Dense);
    }
}

void test_inference_and_wrapped_number_are_supported() {
    {
        const c10::InferenceMode inference{};
        const at::Tensor made_in_inference = at::randn({3});
        CRUCIBLE_TEST_ASSERT(kTest, kind_of(made_in_inference) == TensorKind::DenseInference);
        CRUCIBLE_TEST_ASSERT(kTest, is_minted_as(made_in_inference, TensorKind::DenseInference));
    }
    at::Tensor wrapped = at::scalar_tensor(2.5, at::kDouble);
    wrapped.unsafeGetTensorImpl()->set_wrapped_number(true);
    CRUCIBLE_TEST_ASSERT(kTest, kind_of(wrapped) == TensorKind::WrappedNumber);
    CRUCIBLE_TEST_ASSERT(kTest, is_minted_as(wrapped, TensorKind::WrappedNumber));
    CRUCIBLE_TEST_ASSERT(kTest, is_minted_as(at::Tensor{}, TensorKind::Undefined));
}

void test_each_other_kind_is_refused() {
    CRUCIBLE_TEST_ASSERT(kTest, is_refused_as(at::empty({3}, at::device(at::kMeta)), TensorKind::Meta));
    CRUCIBLE_TEST_ASSERT(kTest, is_refused_as(at::randn({3, 3}).to_sparse(), TensorKind::Sparse));
    CRUCIBLE_TEST_ASSERT(kTest, is_refused_as(at::randn({3, 3}).to_sparse_csr(), TensorKind::SparseCompressed));
    CRUCIBLE_TEST_ASSERT(
        kTest, is_refused_as(at::quantize_per_tensor(at::randn({3}), 0.1, 0, at::kQUInt8), TensorKind::Quantized));
    CRUCIBLE_TEST_ASSERT(kTest, is_refused_as(at::_efficientzerotensor({3}), TensorKind::ZeroTensor));
    CRUCIBLE_TEST_ASSERT(kTest, is_refused_as(at::_nested_tensor_from_tensor_list({at::randn({2}), at::randn({3})}),
                                              TensorKind::Nested));
    // A lazy clone shares the storage of its source until a write, so each of
    // the two has a materializer.
    const at::Tensor source = at::randn({4});
    const at::Tensor lazy = at::_lazy_clone(source);
    CRUCIBLE_TEST_ASSERT(kTest, is_refused_as(lazy, TensorKind::CopyOnWrite));
    CRUCIBLE_TEST_ASSERT(kTest, is_refused_as(source, TensorKind::CopyOnWrite));
}

// A view that a Meta kernel makes of a fake tensor of C++ has the key of the CPU
// and no key Fake, over the storage of the fake tensor, which has no data.  The
// constructor of a TensorImpl from a storage and a key set gives such a tensor.
void test_a_host_key_over_a_meta_storage_is_refused() {
    const at::Tensor meta = at::empty({3}, at::device(at::kMeta));
    CRUCIBLE_TEST_ASSERT(kTest, is_refused_as(at::detail::make_tensor<c10::TensorImpl>(
                                                  c10::Storage(meta.storage()),
                                                  c10::DispatchKeySet(c10::DispatchKey::CPU), meta.dtype()),
                                              TensorKind::Meta));
}

void test_a_rank_past_the_limit_is_refused() {
    const at::Tensor ranked = at::zeros({1, 1, 1, 1, 1, 1, 1, 1});
    CRUCIBLE_TEST_ASSERT(kTest, kind_of(ranked) == TensorKind::Dense);
    const at::Tensor past = at::zeros({1, 1, 1, 1, 1, 1, 1, 1, 1});
    CRUCIBLE_TEST_ASSERT(kTest, is_refused_as(past, TensorKind::RankPastLimit));
}

void test_the_proof_reads_the_plain_fields() {
    const at::Tensor base = at::arange(12, at::kFloat).reshape({3, 4});
    const at::Tensor view = base.slice(1, 1, 3);
    const auto minted = crucible::vessel::mint_supported_tensor(view);
    const ::fixy::AddressKey first_element = ::fixy::mint_address_key(view.const_data_ptr());
    CRUCIBLE_TEST_ASSERT(
        kTest, minted.is_ok_and([first_element](crucible::vessel::SupportedTensor const& supported) noexcept {
            const ::fixy::View<int64_t const> sizes = supported.sizes();
            const ::fixy::View<int64_t const> strides = supported.strides();
            return supported.rank() == 2 && sizes.size() == 2 && strides.size() == 2 && supported.storage_offset() == 1
                && ::fixy::mint_address_key(supported.data_address()) == first_element
                && supported.storage_base() != supported.data_address() && supported.storage_nbytes() == 48;
        }));
}

CRUCIBLE_END_I_KNOW_WHAT_IM_DOING

}  // namespace

int main() {
    test_each_plain_tensor_is_dense();
    test_inference_and_wrapped_number_are_supported();
    test_each_other_kind_is_refused();
    test_a_host_key_over_a_meta_storage_is_refused();
    test_a_rank_past_the_limit_is_refused();
    test_the_proof_reads_the_plain_fields();
    ::fixy::report(::fixy::Sink::Out, "test_vessel_tensor_kind: PASSED\n");
    return 0;
}
