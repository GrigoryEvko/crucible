// mint_shift_count of foundation/Simd.h makes a count of a shift of an integer
// lane other than bool.  A vector holds no bool lane, so the mint refuses the
// lane type bool.

#include <foundation/Simd.h>

int main() { return ::foundation::simd::mint_shift_count<bool>(0).is_some() ? 0 : 1; }
