// A key of the trusted mints serves one call: it does not copy and does not
// move.  A caller can keep the key of the door in a variable, but a trusted
// mint that takes the variable, also through std::move, does not compile.

#include <fixy/Ctx.h>
#include <fixy/Refined.h>

int main() {
    ::fixy::TestRunnerCtx const test{::foundation::effects::testing::test()};
    auto key = fixy::mint_trusted_refinement_key(test);
    return fixy::mint_refined_trusted<fixy::positive>(std::move(key), -1).value();
}
