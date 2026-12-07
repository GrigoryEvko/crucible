// mint_shift_count of foundation/Simd.h makes a count of a shift of an integer
// lane.  A lane of float has no shift, so the mint refuses its lane type.

#include <foundation/Simd.h>

int main() { return ::foundation::simd::mint_shift_count<float>(3).is_some() ? 0 : 1; }
