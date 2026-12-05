// The main of each property test (property_main.h).
//
// The C runtime gives the arguments of main as a count and an array of texts,
// which is a foreign ABI.  So main stands in one ABI region.  It mints the
// plan of the runs from the arguments, and it gives the plan to the body of
// the test.

#include "property_main.h"

#include <fixy/Ctx.h>
#include <fixy/check/Property.h>
#include <fixy/os/Args.h>
#include <foundation/Quarantine.h>
#include <foundation/effects/Effect.h>

CRUCIBLE_I_KNOW_WHAT_IM_DOING("ABI: main takes the arguments of the C runtime as a count and an array of texts")
int main(int argc, char** argv) {
    ::fixy::TestRunnerCtx const test{::foundation::effects::testing::test()};
    auto const flags = ::fixy::check::read_plan_flags(::fixy::os::args(argc, argv));
    return ::crucible::test::run_properties(test, ::fixy::check::mint_property_plan(test, flags.view()));
}
CRUCIBLE_END_I_KNOW_WHAT_IM_DOING
