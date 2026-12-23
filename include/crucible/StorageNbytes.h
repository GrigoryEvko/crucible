#pragma once

// The span in bytes a tensor's storage covers, which a negative stride makes
// a question about the distance between the lowest and the highest offset the
// tensor reaches, not about the product of its extents.
//
// A vector integer multiply has no per-lane overflow flag: it wraps. That
// matters because this function is a boundary against a corrupt or hostile
// descriptor, and a wrapped product understates the span, which would let a
// caller allocate too little.
//
// So the vector path is entered only after a scalar screen. Take the largest
// extent and the largest absolute stride over the live lanes. If their
// product fits, no per-lane product can overflow, because each factor is
// bounded by the one taken. If it does not fit, the scalar routine runs
// instead and reports the overflow at whichever step it occurs.
//
// The two routines must agree bit for bit on every input and every
// instruction set. Four things hold that: each routine tests every live size
// for zero before it computes an extent, the screen removes the only
// unchecked arithmetic from the vector path, every vector operation is
// per-lane so no lane order can be observed, and the fold that follows is the
// same scalar code with the same overflow checks.

#include <crucible/TensorMeta.h>
#include <crucible/Types.h>
#include <fixy/Bands.h>
#include <fixy/Core.h>
#include <foundation/NoObject.h>
#include <foundation/Platform.h>
#include <foundation/Simd.h>

#include <cstddef>
#include <cstdint>

namespace crucible::detail {

// Each function of the span reads its descriptor through a reference, so it is
// pure and not const.  A const function reads no memory, so GCC can drop the
// stores into the descriptor before the call.
[[nodiscard, gnu::pure]] CRUCIBLE_INLINE ::fixy::DetSafe<::fixy::DetSafeTier_v::Pure, ::fixy::Saturated<uint64_t>>
compute_storage_nbytes_scalar_det(ExternalTensorMeta meta) noexcept;
[[nodiscard, gnu::pure]] CRUCIBLE_INLINE ::fixy::DetSafe<::fixy::DetSafeTier_v::Pure, ::fixy::Saturated<uint64_t>>
compute_storage_nbytes_simd_det(ExternalTensorMeta meta) noexcept;

// The grant tag of the DetSafe key of the two `_det` doors of the span.
struct StorageNbytesDetGrant final {};

}  // namespace crucible::detail

// The grant of the DetSafe key of this header (the keys of fixy/Bands.h).  Its
// member is private, and its friends are the two `_det` doors, whose span is a
// function of the descriptor alone.  No object of the class exists.
template <>
struct fixy::DetSafeKeyGrant<crucible::detail::StorageNbytesDetGrant> final
    : ::foundation::NoObject<DetSafeKeyGrant<crucible::detail::StorageNbytesDetGrant>> {
private:
    friend auto ::crucible::detail::compute_storage_nbytes_scalar_det(::crucible::ExternalTensorMeta meta) noexcept
        -> ::fixy::DetSafe<::fixy::DetSafeTier_v::Pure, ::fixy::Saturated<uint64_t>>;
    friend auto ::crucible::detail::compute_storage_nbytes_simd_det(::crucible::ExternalTensorMeta meta) noexcept
        -> ::fixy::DetSafe<::fixy::DetSafeTier_v::Pure, ::fixy::Saturated<uint64_t>>;

    [[nodiscard]] static constexpr DetSafeKey make_() noexcept { return DetSafeKey{}; }
};

namespace crucible::detail {

// Writes the value of one checked step into out, or gives false when the
// step overflowed.  The checked arithmetic of the base gives an Option, and
// the two routines below stop at the first step that has no value.
template <class T>
[[nodiscard]] CRUCIBLE_INLINE constexpr bool take_checked_(::fixy::Option<T> checked, T& out) noexcept {
    return static_cast<::fixy::Option<T>&&>(checked).match(
        [&out](T value) noexcept {
            out = value;
            return true;
        },
        [] noexcept { return false; });
}

// This is the reference, and the routine that the runtime calls:
// crucible::compute_storage_nbytes of MerkleDag.h forwards here. A change to
// the algorithm goes into this routine and into the vector routine together.
//
// A tensor with a live size of zero holds no element, so its span is zero
// bytes. The routine tests every live size for zero before the first extent.
// Thus the extent of a different dimension cannot saturate the span first,
// and the order of the dimensions does not change the answer. The vector
// routine tests the sizes in the same place. test/test_storage_nbytes_simd.cpp
// and the property prop_storage_nbytes_simd_equivalence compare the two.
//
// The routine is constexpr because the public entry point is.
//
// A descriptor comes from outside the process, so the two routines read it
// only as the check of a validator (validate of fixy/Tagged.h), below.

[[nodiscard, gnu::pure]] CRUCIBLE_INLINE constexpr ::fixy::Saturated<uint64_t>
measure_storage_scalar_(const TensorMeta& raw) noexcept {
    using Sat = ::fixy::Saturated<uint64_t>;
    if (raw.ndim == 0) {
        return Sat::exact(element_size(raw.dtype).raw());
    }
    for (uint8_t d = 0; d < raw.ndim; ++d) {
        if (raw_tensor_dim(raw.sizes[d]) == 0) return Sat::exact(uint64_t{0});
    }
    int64_t max_offset = 0;
    int64_t min_offset = 0;
    for (uint8_t d = 0; d < raw.ndim; ++d) {
        const int64_t size = raw_tensor_dim(raw.sizes[d]);
        const int64_t stride = raw_tensor_dim(raw.strides[d]);
        // A hostile descriptor can hold a negative size. The subtraction is
        // modular, so it is defined for every size: INT64_MIN gives INT64_MAX.
        // The product can still overflow.
        const int64_t size_minus_one = static_cast<int64_t>(static_cast<uint64_t>(size) - uint64_t{1});
        int64_t dim_extent_bytes = 0;
        if (!take_checked_(::foundation::core::checked_mul(size_minus_one, stride), dim_extent_bytes)) [[unlikely]] {
            return Sat::clamped_at_max();
        }
        if (dim_extent_bytes > 0) {
            if (!take_checked_(::foundation::core::checked_add(max_offset, dim_extent_bytes), max_offset))
                [[unlikely]] {
                return Sat::clamped_at_max();
            }
        } else {
            if (!take_checked_(::foundation::core::checked_add(min_offset, dim_extent_bytes), min_offset))
                [[unlikely]] {
                return Sat::clamped_at_max();
            }
        }
    }
    // The difference can overflow when the two offsets sit at opposite ends
    // of the int64 range.
    int64_t span_signed = 0;
    if (!take_checked_(::foundation::core::checked_sub(max_offset, min_offset), span_signed)) [[unlikely]] {
        return Sat::clamped_at_max();
    }
    if (!take_checked_(::foundation::core::checked_add(span_signed, int64_t{1}), span_signed)) [[unlikely]] {
        return Sat::clamped_at_max();
    }
    // The span is non-negative, because the running maximum never falls
    // below zero and the running minimum never rises above it. That is what
    // makes the unsigned conversion below safe.
    uint64_t total_bytes = 0;
    if (!take_checked_(::foundation::core::checked_mul(static_cast<uint64_t>(span_signed),
                                                       static_cast<uint64_t>(element_size(raw.dtype).raw())),
                       total_bytes)) [[unlikely]] {
        return Sat::clamped_at_max();
    }
    return Sat::exact(total_bytes);
}

// The screen leans one way. Answering false for an input that would in fact
// have been safe costs a fall back to the scalar routine. Answering true for
// an input that is not safe is a defect.

[[nodiscard, gnu::pure]] CRUCIBLE_INLINE bool is_storage_simd_safe_(const TensorMeta& raw) noexcept {
    using ::foundation::simd::i64x8;

    // The descriptor is aligned for its element type and no further, so the
    // load must not assume vector alignment.
    auto sizes = ::foundation::simd::load<i64x8>(raw.sizes.lanes());
    auto strides = ::foundation::simd::load<i64x8>(raw.strides.lanes());

    auto valid_mask = ::foundation::simd::prefix_mask<i64x8>(static_cast<int>(raw.ndim));

    // Each lane is made safe before any arithmetic, because a dead lane and a
    // hostile live lane can hold any value. A dead lane becomes size one and
    // stride zero, so it cannot win either reduction below.
    const i64x8 one(1);
    auto live_sizes = ::foundation::simd::select(valid_mask, sizes, one);

    // The bound below holds for sizes of one or more only, so a live size
    // below one sends the input to the scalar routine, which takes every
    // size. The caller has already returned for a size of zero. The clamp
    // keeps the subtraction defined on such a lane.
    const bool every_size_positive = !any_of(live_sizes < one);
    auto sizes_minus_one = ::foundation::simd::max(live_sizes, one) - one;

    // Negating the most negative int64 is undefined, so that one stride is
    // clamped to -INT64_MAX first. Its absolute value is then INT64_MAX, which
    // forces the screen to fail and the scalar routine to run.
    auto live_strides = ::foundation::simd::select(valid_mask, strides, i64x8(0));
    auto strides_clamped = ::foundation::simd::max(live_strides, i64x8(-INT64_MAX));
    auto strides_abs = ::foundation::simd::select(strides_clamped >= i64x8(0), strides_clamped, -strides_clamped);

    const int64_t max_smo = ::foundation::simd::reduce_max(sizes_minus_one);
    const int64_t max_str = ::foundation::simd::reduce_max(strides_abs);

    const bool bound_fits = ::foundation::core::checked_mul(max_smo, max_str).is_some();
    return every_size_positive & bound_fits;
}

[[nodiscard, gnu::pure]] CRUCIBLE_INLINE ::fixy::Saturated<uint64_t>
measure_storage_simd_(const TensorMeta& raw) noexcept {
    using Sat = ::fixy::Saturated<uint64_t>;
    if (raw.ndim == 0) {
        return Sat::exact(element_size(raw.dtype).raw());
    }

    using ::foundation::simd::i64x8;

    // The descriptor is aligned for its element type and no further.
    auto sizes = ::foundation::simd::load<i64x8>(raw.sizes.lanes());
    auto strides = ::foundation::simd::load<i64x8>(raw.strides.lanes());

    auto valid_mask = ::foundation::simd::prefix_mask<i64x8>(static_cast<int>(raw.ndim));

    auto zero_size_mask = (sizes == i64x8(0)) && valid_mask;
    if (any_of(zero_size_mask)) [[unlikely]] {
        return Sat::exact(uint64_t{0});
    }

    if (!is_storage_simd_safe_(raw)) [[unlikely]] {
        return measure_storage_scalar_(raw);
    }

    // The screen above is what licenses this unchecked multiply: each live
    // size is one or more, and each live product is bounded. A dead lane
    // becomes size one and stride zero before any arithmetic, so it
    // multiplies to zero and adds nothing to either running offset.
    const i64x8 one(1);
    auto sizes_minus_one = ::foundation::simd::select(valid_mask, sizes, one) - one;
    auto extents = sizes_minus_one * ::foundation::simd::select(valid_mask, strides, i64x8(0));

    // The lanes reach the array through the bytes of the register.
    const auto extent_bytes = ::fixy::build_fixed_array<std::byte, sizeof(i64x8)>(
        [&extents](auto run) noexcept { ::foundation::simd::store(extents, std::move(run)); });
    const auto extents_buf = ::fixy::bit_cast<::fixy::FixedArray<int64_t, 8>>(extent_bytes);

    int64_t max_offset = 0;
    int64_t min_offset = 0;
    for (uint8_t d = 0; d < raw.ndim; ++d) {
        const int64_t e = extents_buf.at(::fixy::Index<8>::check(d).expect("a TensorMeta holds at most 8 dimensions"));
        if (e > 0) {
            if (!take_checked_(::foundation::core::checked_add(max_offset, e), max_offset)) [[unlikely]] {
                return Sat::clamped_at_max();
            }
        } else {
            if (!take_checked_(::foundation::core::checked_add(min_offset, e), min_offset)) [[unlikely]] {
                return Sat::clamped_at_max();
            }
        }
    }

    int64_t span_signed = 0;
    if (!take_checked_(::foundation::core::checked_sub(max_offset, min_offset), span_signed)) [[unlikely]] {
        return Sat::clamped_at_max();
    }
    if (!take_checked_(::foundation::core::checked_add(span_signed, int64_t{1}), span_signed)) [[unlikely]] {
        return Sat::clamped_at_max();
    }
    uint64_t total_bytes = 0;
    if (!take_checked_(::foundation::core::checked_mul(static_cast<uint64_t>(span_signed),
                                                       static_cast<uint64_t>(element_size(raw.dtype).raw())),
                       total_bytes)) [[unlikely]] {
        return Sat::clamped_at_max();
    }
    return Sat::exact(total_bytes);
}

// The two validators of a descriptor from outside for its storage span.  Each
// descriptor has a span, and a span past the largest count of 64 bits
// saturates, so each check admits each descriptor and gives its span under
// Sanitized.  The scalar check is the reference, and the vector check screens
// its input and falls back to the scalar routine.
struct ScalarStorageSpan {
    using earned_tag = ::fixy::tags::source::Sanitized;
    [[nodiscard, gnu::pure]] CRUCIBLE_INLINE static constexpr ::fixy::Saturated<uint64_t>
    check(const TensorMeta& raw) noexcept {
        return measure_storage_scalar_(raw);
    }
};

struct SimdStorageSpan {
    using earned_tag = ::fixy::tags::source::Sanitized;
    [[nodiscard, gnu::pure]] CRUCIBLE_INLINE static ::fixy::Saturated<uint64_t> check(const TensorMeta& raw) noexcept {
        return measure_storage_simd_(raw);
    }
};

// The span of the storage of a descriptor from outside, through each
// validator, with and without the DetSafe band of a pure computation.
[[nodiscard, gnu::pure]] CRUCIBLE_INLINE constexpr ::fixy::Saturated<uint64_t>
compute_storage_nbytes_scalar(ExternalTensorMeta meta) noexcept {
    return ::fixy::validate<ScalarStorageSpan>(std::move(meta)).into();
}

[[nodiscard, gnu::pure]]
CRUCIBLE_INLINE ::fixy::DetSafe<::fixy::DetSafeTier_v::Pure, ::fixy::Saturated<uint64_t>>
compute_storage_nbytes_scalar_det(ExternalTensorMeta meta) noexcept {
    return ::fixy::mint_band<::fixy::DetSafe<::fixy::DetSafeTier_v::Pure, ::fixy::Saturated<uint64_t>>>(
        ::fixy::DetSafeKeyGrant<StorageNbytesDetGrant>::make_(), compute_storage_nbytes_scalar(std::move(meta)));
}

[[nodiscard, gnu::pure]] CRUCIBLE_INLINE ::fixy::Saturated<uint64_t>
compute_storage_nbytes_simd(ExternalTensorMeta meta) noexcept {
    return ::fixy::validate<SimdStorageSpan>(std::move(meta)).into();
}

[[nodiscard, gnu::pure]]
CRUCIBLE_INLINE ::fixy::DetSafe<::fixy::DetSafeTier_v::Pure, ::fixy::Saturated<uint64_t>>
compute_storage_nbytes_simd_det(ExternalTensorMeta meta) noexcept {
    return ::fixy::mint_band<::fixy::DetSafe<::fixy::DetSafeTier_v::Pure, ::fixy::Saturated<uint64_t>>>(
        ::fixy::DetSafeKeyGrant<StorageNbytesDetGrant>::make_(), compute_storage_nbytes_simd(std::move(meta)));
}

}  // namespace crucible::detail
