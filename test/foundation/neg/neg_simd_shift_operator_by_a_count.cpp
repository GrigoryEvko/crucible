// A vec of foundation/Simd.h has no shift operator.  A count of run time can
// reach the width of a lane, and an arithmetic shift of a lane of 64 bits by
// 64 gave other bits at x86-64, x86-64-v3 and x86-64-v4.  A shift takes a
// constant count, or a ShiftCount of mint_shift_count.

#include <foundation/Simd.h>

int main() {
    int const count = 64;
    ::foundation::simd::vec<long, 4> const shifted = ::foundation::simd::vec<long, 4>{-5L} >> count;
    return static_cast<int>(shifted[::foundation::core::index<0>()]);
}
