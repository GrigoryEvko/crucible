// shift_right<S> of foundation/Simd.h takes a constant count below the width of
// a lane.  A shift of a lane of 64 bits by 64 is undefined in C++, so the
// constraint refuses it.

#include <foundation/Simd.h>

#include <cstdint>

int main() {
    ::foundation::simd::u64x4 const shifted = ::foundation::simd::shift_right<64>(::foundation::simd::u64x4{5ULL});
    return static_cast<int>(shifted[::foundation::core::index<0>()]);
}
