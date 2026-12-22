// A unit of test_core_fused_product: the checks of the doubles.
// fused_product_checks.h tells why each type has a unit of its own.

#include "fused_product_checks.h"

#include <fixy/Ctx.h>
#include <fixy/check/Check.h>
#include <foundation/effects/Effect.h>

namespace {

// The context of the test, which each check of the Check family takes.
constexpr ::fixy::TestRunnerCtx kTest{::foundation::effects::testing::test()};

}  // namespace

namespace crucible::test {

void check_the_fused_products_of_doubles() { check_the_fused_products<double>(kTest); }

}  // namespace crucible::test
