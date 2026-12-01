// Negative compile test. This file must fail to compile.
//
// enable writes the handles into a run that its caller lends as the one
// writer. A View of const handles is no such run, and no handle list gives
// a View that writes.  The plan is a parameter, so the probe holds only the
// View.

#include <crucible/cog/SrIov.h>

#include <foundation/core/List.h>

// The enable path is a stub, and its deprecation is not the error under
// test.
#pragma GCC diagnostic ignored "-Wdeprecated-declarations"

namespace sriov = crucible::cog::sriov;

[[nodiscard]] inline bool enable_into_const_view(sriov::DeclaredSrIovPlan plan) {
    ::foundation::core::FixedList<sriov::VfHandle, 1> handles{};
    auto result = sriov::enable(plan, handles.view());
    return result.is_ok();
}

int main() { return 0; }
