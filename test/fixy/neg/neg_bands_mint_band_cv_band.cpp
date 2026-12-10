// mint_band names the band it builds exactly, so the tier a site asserts
// is spelled at that site.  A const-qualified band is not that spelling.

#include <fixy/Bands.h>
#include <fixy/Ctx.h>

int main() {
    ::fixy::TestRunnerCtx const test{::foundation::effects::testing::test()};
    auto const pure = fixy::mint_band<fixy::det_safe::Pure<int> const>(fixy::mint_det_safe_key(test), 7);
    return pure.peek();
}
