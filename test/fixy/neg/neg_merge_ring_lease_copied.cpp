// Negative-compile test.  This file must fail to compile.
//
// A lease is the one producer of its lane (the lanes of
// fixy/concurrent/MergeRing.h).  A copy of a lease would be a second producer
// of the SPSC ring of the lane, and two producers race on its head.
//
// Expected diagnostic: the copy constructor of a lease is deleted.

#include <fixy/concurrent/MergeRing.h>

namespace {

namespace cc = ::fixy::concurrent;

struct Owner final {};

using Ring = cc::MergeRing<int, cc::LaneCells{8}, cc::LaneCount{2}, Owner>;

[[maybe_unused]] void copy_the_lease(Ring::LaneLease const& lease) noexcept {
    Ring::LaneLease const second = lease;
    static_cast<void>(second.lane());
}

}  // namespace

int main() { return 0; }
