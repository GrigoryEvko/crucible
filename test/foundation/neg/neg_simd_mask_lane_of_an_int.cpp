// A lane of a mask of foundation/Simd.h is an Index of the lane count.  An
// int lane can be below zero, so the subscript of an int is deleted with its
// reason.

#include <foundation/Simd.h>

int main() {
    int const lane = -1;
    ::foundation::simd::vec<int, 4> const lanes{7};
    auto const equal = lanes == lanes;
    return equal[lane] ? 0 : 1;
}
