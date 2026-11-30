// Negative-compile test. This file must fail to compile.
//
// compute_storage_nbytes takes ExternalTensorMeta, ::fixy::Tagged<const
// TensorMeta&, source::External>.  A TensorMeta under a different
// provenance tag cannot be passed as if it were External.  Two Tagged
// instantiations with different tags do not convert into each other.
//
// The view here is minted FromUser and retagged Sanitized along the
// admitted edge, so the only defect is the tag at the call.  An External
// view takes no retag.
//
// Distinct mismatch class from neg_storage_nbytes_raw_tensor_meta.cpp:
//   * Companion: a raw TensorMeta is refused at the call.
//   * This fixture: a view under another tag is refused at the call.

#include <crucible/MerkleDag.h>

int main() {
    crucible::TensorMeta meta{};
    meta.set_shape(crucible::vector_tensor_shape(::crucible::tensor_dim(8)));
    meta.dtype = crucible::ScalarType::Float;

    auto sanitized = ::fixy::mint_tagged<::fixy::tags::source::FromUser, const crucible::TensorMeta&>(meta)
                         .retag<::fixy::tags::source::Sanitized>();

    // must fail: Tagged<const TensorMeta&, Sanitized> is not
    // ExternalTensorMeta.
    auto bytes = crucible::compute_storage_nbytes(sanitized);
    (void)bytes;
    return 0;
}
