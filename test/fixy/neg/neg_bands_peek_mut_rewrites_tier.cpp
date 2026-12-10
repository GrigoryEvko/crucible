// A write in place would keep the Pure tier over bytes that rand()
// produced.  The tier is a claim about the bytes, so the keyless mutable
// reference does not exist on a band.

#include <fixy/Bands.h>
#include <fixy/Ctx.h>

#include <cstdlib>

int main() {
    ::fixy::TestRunnerCtx const test{::foundation::effects::testing::test()};
    auto pure = fixy::mint_band<fixy::det_safe::Pure<int>>(fixy::mint_det_safe_key(test), 7);
    pure.peek_mut() = std::rand();
    return pure.peek();
}
