// A unit of test_pointwise: the properties of the add of 4-byte integers, of
// the negate of 8-byte integers and of the add of 2-byte integers on the
// scalar path.  pointwise_rig.h tells why the tests compile in more than one
// unit.

#include "pointwise_rig.h"

#include <cstdint>

namespace test_pointwise {

void test_the_integer_cases(::fixy::TestRunnerCtx const& test, PropertyPlan const& plan) noexcept {
    pointwise_agrees_with_walk<std::uint32_t, 2>(test, plan, "uint32 add", Add{});
    pointwise_agrees_with_walk<std::int64_t, 1>(test, plan, "int64 negate", Negate{});
    pointwise_agrees_with_walk<std::uint16_t, 2>(test, plan, "uint16 add on the scalar path", Add{});
}

}  // namespace test_pointwise
