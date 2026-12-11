// A unit of test_pointwise: the property of the negate of 8-byte integers.
// pointwise_rig.h tells why the tests compile in more than one unit.

#include "pointwise_rig.h"

#include <cstdint>

namespace test_pointwise {

void test_the_int64_negate(::fixy::TestRunnerCtx const& test, PropertyPlan const& plan) noexcept {
    pointwise_agrees_with_walk<std::int64_t, 1>(test, plan, "int64 negate", Negate{});
}

}  // namespace test_pointwise
