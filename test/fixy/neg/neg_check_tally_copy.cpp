// Negative compile test.  This file must fail to compile.
//
// A Tally counts the checks of one test.  A copy of the Tally that the door
// lends would count a failure two times, or lose the failures of the copy,
// so the copy constructor is deleted with its reason.
//
// Expected diagnostic: a use of the deleted copy constructor of Tally, with
// its reason.

#include <fixy/Ctx.h>
#include <fixy/check/Check.h>

int main() {
    ::fixy::TestRunnerCtx const test{::foundation::effects::testing::test()};
    ::fixy::check::run_counted_checks(test, "tally_copy", [](::fixy::check::Tally& checks) noexcept {
        ::fixy::check::Tally copy{checks};
        CRUCIBLE_TEST_EXPECT(copy, true);
    });
    return 0;
}
