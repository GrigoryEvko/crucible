// A Linear over a Linear stacks two exactly-once obligations on one value,
// and adds no guarantee.  The clause of mint_linear refuses the inner
// Linear at the call, before the assertion of the class body.

#include <fixy/Qtt.h>

int main() {
    static_cast<void>(fixy::mint_linear<fixy::Linear<int>>(fixy::mint_linear<int>(7)));
    return 0;
}
