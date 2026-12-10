// A key of a band serves one call: it does not copy and does not move.  A
// caller can keep the key of the door in a variable, but a mint that takes
// the variable, also through std::move, does not compile.

#include <fixy/Bands.h>
#include <fixy/Ctx.h>

int main() {
    ::fixy::TestRunnerCtx const test{::foundation::effects::testing::test()};
    auto key = fixy::mint_opaque_lifetime_key(test);
    return fixy::mint_band<fixy::opaque_lifetime::PerFleet<int>>(std::move(key), 7).peek();
}
