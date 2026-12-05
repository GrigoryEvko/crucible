#pragma once

// The entry of each property test of fixy/check/Property.h.
//
// The shared main of property_main.cpp mints the plan from the arguments of
// main, through the argument door of fixy/os/Args.h, and calls
// run_properties.  Each property test defines run_properties in place of
// main.  The CMake function crucible_property_test of test/CMakeLists.txt
// links the shared main into the test and gives the test the label property,
// so `loop evidence run search` runs it with the flags --seed= and --scale=.

#include <fixy/Ctx.h>
#include <fixy/check/Property.h>

namespace crucible::test {

// The body of a property test.  Its result is the exit status of the test.
[[nodiscard]] int run_properties(::fixy::TestRunnerCtx const& test, ::fixy::check::PropertyPlan const& plan);

}  // namespace crucible::test
