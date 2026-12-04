// A Linear owes exactly one consume.  An Affine over it makes that consume
// optional, so a caller that wraps a Linear to get past its obligation
// drops the obligation in silence.  The clause of mint_affine refuses the
// Linear at the call, before the assertion of the class body.

#include <fixy/Qtt.h>

int main() {
    static_cast<void>(fixy::mint_affine<fixy::Linear<int>>(fixy::mint_linear<int>(7)));
    return 0;
}
