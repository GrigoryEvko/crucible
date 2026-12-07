#pragma once

// Eight independent Philox streams advanced together, one per lane.
//
// The inputs are in lane-major order: lane i of every input vector belongs to
// the i-th stream, and lane i of every output vector is that stream's result.
// That is the layout a caller already has when it draws numbers for eight
// consecutive elements of a tensor.
//
// Every operation here is lane-wise and there is no reduction, so each lane
// is bit-identical to what the scalar routine produces for the same inputs on
// any instruction set. The truncating product is unsigned wraparound, which
// is defined. The high half comes from widening to sixty-four bits and
// shifting, which is what the scalar routine's high-multiply does.
//
// The vectors of the batch are vectors of the target, so the batch and its
// function are in the inline namespace CRUCIBLE_SIMD_TARGET (the target
// namespace of foundation/Platform.h).  Two units of two targets keep their
// own body.

#include <fixy/Core.h>
#include <foundation/Platform.h>
#include <foundation/Simd.h>

#include <cstdint>

namespace crucible::detail {
inline namespace CRUCIBLE_SIMD_TARGET {

struct PhiloxBatch8 {
    ::foundation::simd::u32x8 r0;
    ::foundation::simd::u32x8 r1;
    ::foundation::simd::u32x8 r2;
    ::foundation::simd::u32x8 r3;
};

[[nodiscard, gnu::const]] CRUCIBLE_INLINE PhiloxBatch8
philox_batch8(::foundation::simd::u32x8 ctr0, ::foundation::simd::u32x8 ctr1, ::foundation::simd::u32x8 ctr2,
              ::foundation::simd::u32x8 ctr3, ::foundation::simd::u32x8 key0, ::foundation::simd::u32x8 key1) noexcept {
    using ::foundation::simd::u32x8;
    using ::foundation::simd::u64x8;

    const u32x8 m0(::fixy::Philox4x32::multiplier0);
    const u32x8 m1(::fixy::Philox4x32::multiplier1);
    const u32x8 w0(::fixy::Philox4x32::weyl_step0);
    const u32x8 w1(::fixy::Philox4x32::weyl_step1);

    for (int round = 0; round < 10; ++round) {
        const u32x8 lo0 = ctr0 * m0;
        const u32x8 lo1 = ctr2 * m1;

        // The widening conversion zero-extends each lane, so the product
        // is the full unsigned one and its upper half is what the shift
        // recovers.
        const u64x8 prod0 = u64x8(ctr0) * u64x8(m0);
        const u64x8 prod1 = u64x8(ctr2) * u64x8(m1);
        const u32x8 hi0 = static_cast<u32x8>(::foundation::simd::shift_right<32>(prod0));
        const u32x8 hi1 = static_cast<u32x8>(::foundation::simd::shift_right<32>(prod1));

        // All four new words are named before any is stored back, because
        // three of them read words the store would otherwise overwrite.
        const u32x8 nctr0 = hi1 ^ ctr1 ^ key0;
        const u32x8 nctr1 = lo1;
        const u32x8 nctr2 = hi0 ^ ctr3 ^ key1;
        const u32x8 nctr3 = lo0;
        ctr0 = nctr0;
        ctr1 = nctr1;
        ctr2 = nctr2;
        ctr3 = nctr3;

        key0 = key0 + w0;
        key1 = key1 + w1;
    }

    return {ctr0, ctr1, ctr2, ctr3};
}

}  // namespace CRUCIBLE_SIMD_TARGET
}  // namespace crucible::detail
