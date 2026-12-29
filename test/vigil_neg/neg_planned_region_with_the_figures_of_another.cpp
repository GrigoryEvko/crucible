// Negative-compile test.  This file must fail to compile.
//
// The figures of a packing hold for the offsets of its own slots.  A pool of
// the figures of one region can be too small for the slots of a second region.
// So no code puts the figures of one region beside the parcel of another: the
// constructor of PlannedRegion is private to the packing
// (crucible/BackgroundThread.h).

#include <crucible/BackgroundThread.h>
#include <fixy/Core.h>

#include <utility>

// Both regions are parameters, so the fixture builds no region.
[[maybe_unused]] static crucible::PlannedRegion mix_regions(crucible::PlannedRegion first,
                                                            crucible::PlannedRegion second) {
    auto [parts, own_figures] = std::move(second).open();
    return crucible::PlannedRegion{std::move(parts), std::move(first).open().at(::fixy::index<1>())};
}

int main() { return 0; }
