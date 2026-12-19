// Negative-compile test.  This file must fail to compile.
//
// A push into a merge ring is a member of the lease of a lane (the lanes of
// fixy/concurrent/MergeRing.h).  The lease names its ring and its lane, so a
// lease of one ring never pushes into a lane of another ring of the same
// type.  The ring has no push door, which would take a lease and so let a
// lease of one ring write the lane of another.
//
// Expected diagnostic: the ring has no member try_push.

#include <fixy/concurrent/MergeRing.h>

namespace {

namespace cc = ::fixy::concurrent;

struct Owner final {};

using Ring = cc::MergeRing<int, cc::LaneCells{8}, cc::LaneCount{2}, Owner>;

[[maybe_unused]] bool push_on_the_ring(Ring& ring, Ring::LaneLease const& lease) noexcept {
    return ring.try_push(lease, 7);
}

}  // namespace

int main() { return 0; }
