// Negative-compile test.  This file must fail to compile.
//
// The publish takes a PlannedRegion with no test of its packing.  The slots of
// the parts of a build have no offset yet.  So only the last step of a packing
// makes a PlannedRegion, and its constructor is private
// (crucible/BackgroundThread.h).

#include <crucible/BackgroundThread.h>

#include <utility>

// The parts are a parameter, so the fixture builds no region.
[[maybe_unused]] static crucible::PlannedRegion skip_the_plan(crucible::BuiltRegion::Parts parts) {
    return crucible::PlannedRegion{std::move(parts), ::fixy::Option<crucible::PlanFigures>{}};
}

int main() { return 0; }
