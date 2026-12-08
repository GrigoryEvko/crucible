// A lane of a vec of foundation/Simd.h is an Index of the lane count.  An int
// lane can pass the vector, so the subscript of an int is deleted with its
// reason.

#include <foundation/Simd.h>

int main() {
    int const lane = 4;
    ::foundation::simd::vec<int, 4> const lanes{7};
    return lanes[lane];
}
