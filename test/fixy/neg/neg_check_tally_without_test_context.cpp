// Negative compile test.  This file must fail to compile.
//
// A Tally counts the checks of a test, and only a test counts them.  The
// foreground context owns no Test capability, so the concept TestContext
// refuses the door of the Tally.
//
// Expected diagnostic: run_counted_checks has no viable candidate, and the
// note names the concept.

#include <fixy/check/Check.h>

namespace eff = foundation::effects;

int main() {
    auto const ctx = eff::testing::foreground();
    ::fixy::check::run_counted_checks(ctx, "tally_without_test_context", [](::fixy::check::Tally&) noexcept {});
    return 0;
}
