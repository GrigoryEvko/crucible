#pragma once

// A per-tensor hash of the extents and strides: the sum modulo 2^64 of each
// extent and each stride times the constant of its lane.
//
// The vector routine and the scalar one must agree bit for bit on every
// instruction set. What licenses that is the wrapping sum being associative
// and commutative over integers: the two routines combine the same terms in
// different orders and still land on the same value. The lane count is fixed
// rather than derived from the target, so lane d is dimension d everywhere,
// and each term is a product modulo 2^64.

#include <crucible/TensorMeta.h>
#include <fixy/Bands.h>
#include <fixy/Tagged.h>
#include <foundation/NoObject.h>
#include <foundation/Platform.h>
#include <foundation/Simd.h>
#include <foundation/reflect/Mix.h>

#include <cstdint>
#include <type_traits>

namespace crucible {

// The value is reproducible from the descriptor's bytes, but it is not on
// its own a key that may be persisted. The two wrappers make a consumer
// acknowledge both before mixing or exporting the bits.
using DimHash = ::fixy::Tagged<uint64_t, ::crucible::hash_family::FamilyB>;
using DimHashDet = ::fixy::DetSafe<::fixy::DetSafeTier_v::Pure, DimHash>;

[[nodiscard]] inline constexpr DimHash dim_hash(uint64_t hash) noexcept {
    return ::fixy::mint_tagged<::crucible::hash_family::FamilyB>(hash);
}

[[nodiscard]] inline constexpr uint64_t raw_dim_hash(const DimHash& hash) noexcept { return hash.value(); }

[[nodiscard]] inline constexpr uint64_t raw_dim_hash(const DimHashDet& hash) noexcept {
    return raw_dim_hash(hash.peek());
}

}  // namespace crucible

namespace crucible::detail {

[[nodiscard, gnu::pure]] CRUCIBLE_INLINE DimHashDet dim_hash_simd_det(const TensorMeta& meta) noexcept;
[[nodiscard, gnu::pure]] CRUCIBLE_INLINE DimHashDet dim_hash_scalar_det(const TensorMeta& meta) noexcept;

// The grant tag of the DetSafe key of the two `_det` doors of the hash.
struct DimHashDetGrant final {};

}  // namespace crucible::detail

// The grant of the DetSafe key of this header (the keys of fixy/Bands.h).  Its
// member is private, and its friends are the two `_det` doors, whose hash is a
// function of the bytes of the descriptor alone.  No object of the class
// exists.
template <>
struct fixy::DetSafeKeyGrant<crucible::detail::DimHashDetGrant> final
    : ::foundation::NoObject<DetSafeKeyGrant<crucible::detail::DimHashDetGrant>> {
private:
    friend auto ::crucible::detail::dim_hash_simd_det(const ::crucible::TensorMeta& meta) noexcept
        -> ::crucible::DimHashDet;
    friend auto ::crucible::detail::dim_hash_scalar_det(const ::crucible::TensorMeta& meta) noexcept
        -> ::crucible::DimHashDet;

    [[nodiscard]] static constexpr DetSafeKey make_() noexcept { return DetSafeKey{}; }
};

namespace crucible::detail {

// The constant of a number: an odd word that fmix64 makes of it.  No constant is
// a small multiple of another one.  With constants that are multiples of one
// seed, the extents [2, 1] and [4, 2] gave one word, because 2 * 1 and 1 * 2 are
// equal, and so did [17] at the offset 1 and [34] at the offset 2.
[[nodiscard]] consteval uint64_t dim_mix_of(uint64_t number) noexcept {
    return ::foundation::reflect::fmix64(number * 0x9E3779B97F4A7C15ULL) | 1;
}

// A constant for each lane: one table for the extents and one for the strides.
//
// Two descriptors have one sum exactly when the sum of (difference of a lane)
// times (constant of the lane) is 0 modulo 2^64.  So the lanes with one value
// in both take no part, and these rules hold for each value of them:
//
//   one lane     An odd constant times a difference is 0 only for the
//                difference 0, so the two sums differ.
//   two lanes    The two sums differ when each difference is less than
//                kDimMixProvenBound.  The check file of this header proves it
//                for each pair of constants, with the constants of the storage
//                offset and of the source.  For a source and one lane, it
//                proves it for each difference of the source.
//   more lanes   No proof: the two sums differ but for one chance in 2^64.
//                test_tensor_words compares each pair of the descriptors of
//                many small views.
//
// A sum of products needs no mix of each term, and the fold that takes the word
// mixes it one time.
inline constexpr ::fixy::FixedArray<uint64_t, kMaxTensorNDim> kDimMixExtents{
    dim_mix_of(1), dim_mix_of(2), dim_mix_of(3), dim_mix_of(4),
    dim_mix_of(5), dim_mix_of(6), dim_mix_of(7), dim_mix_of(8),
};
inline constexpr ::fixy::FixedArray<uint64_t, kMaxTensorNDim> kDimMixStrides{
    dim_mix_of(9),  dim_mix_of(10), dim_mix_of(11), dim_mix_of(12),
    dim_mix_of(13), dim_mix_of(14), dim_mix_of(15), dim_mix_of(16),
};

// The constant of the storage offset of a tensor (pack_tensor_word of
// crucible/MerkleDag.h).  An offset of zero adds nothing to a sum.
inline constexpr uint64_t kStorageOffsetMix = dim_mix_of(17);

// The constant of the source of the storage of a tensor (StorageSource of
// crucible/Types.h).  The source none adds nothing to a sum.  The word of a
// source has 32 bits, so two sources can differ by more than the bound of the
// proof.  The number 25 is the first one after 17 whose constant keeps that bound
// against each lane for each difference of 32 bits.
inline constexpr uint64_t kStorageSourceMix = dim_mix_of(25);

// The bound of the proof for two lanes: 2^28.
inline constexpr uint64_t kDimMixProvenBound = uint64_t{1} << 28;

// The descriptor's dimension count must not exceed the lane count, which its
// own layout already guarantees.
[[nodiscard, gnu::pure]] CRUCIBLE_INLINE uint64_t dim_hash_simd(const TensorMeta& meta) noexcept {
    using ::foundation::simd::i64x8;
    using ::foundation::simd::u64x8;

    // The full width is loaded even for a descriptor of lower rank. The read
    // stays in bounds because each block is exactly the lane count wide, and
    // the values past the dimension count never reach the result: the
    // reduction below is masked to that count. So this routine does not
    // depend on the tail lanes being zero, and a reader looking for what does
    // will find it named in TensorMeta.h.
    //
    // The load is the element-aligned form. The descriptor is aligned for
    // its element type and no further, so the vector-aligned form would be
    // unsound even though each array is a full vector wide.
    auto sizes = ::foundation::simd::load<i64x8>(meta.sizes.lanes());
    auto strides = ::foundation::simd::load<i64x8>(meta.strides.lanes());

    // The first half of the constant table is for extents and the second
    // half for strides. Element-aligned again: the table is a plain global.
    auto mix_lo = ::foundation::simd::load<u64x8>(kDimMixExtents.view());
    auto mix_hi = ::foundation::simd::load<u64x8>(kDimMixStrides.view());

    // Reinterpreted as unsigned to match the scalar routine's arithmetic.
    u64x8 sizes_u(sizes);
    u64x8 strides_u(strides);

    u64x8 combined = (sizes_u * mix_lo) + (strides_u * mix_hi);

    // Only the live lanes are folded. Zero is the identity of the sum, so the
    // mask and a select over zero would be equivalent, but the masked reduction
    // avoids materializing the intermediate.
    auto valid_mask = ::foundation::simd::prefix_mask<u64x8>(static_cast<int>(meta.ndim));
    return ::foundation::simd::reduce_add(combined, valid_mask);
}

[[nodiscard, gnu::pure]] CRUCIBLE_INLINE DimHashDet dim_hash_simd_det(const TensorMeta& meta) noexcept {
    return ::fixy::mint_band<DimHashDet>(::fixy::DetSafeKeyGrant<DimHashDetGrant>::make_(),
                                         dim_hash(dim_hash_simd(meta)));
}

// The reference. A change to the algorithm has to land here and in the
// vector routine in one step, or the two stop agreeing.
[[nodiscard, gnu::pure]] CRUCIBLE_INLINE uint64_t dim_hash_scalar(const TensorMeta& meta) noexcept {
    uint64_t result = 0;
    for (::fixy::Index<kMaxTensorNDim> d : kDimMixExtents.indices()) {
        if (d.raw() >= meta.ndim) break;
        result += static_cast<uint64_t>(raw_tensor_dim(meta.sizes[d.raw()])) * kDimMixExtents.at(d);
        result += static_cast<uint64_t>(raw_tensor_dim(meta.strides[d.raw()])) * kDimMixStrides.at(d);
    }
    return result;
}

[[nodiscard, gnu::pure]] CRUCIBLE_INLINE DimHashDet dim_hash_scalar_det(const TensorMeta& meta) noexcept {
    return ::fixy::mint_band<DimHashDet>(::fixy::DetSafeKeyGrant<DimHashDetGrant>::make_(),
                                         dim_hash(dim_hash_scalar(meta)));
}

}  // namespace crucible::detail
