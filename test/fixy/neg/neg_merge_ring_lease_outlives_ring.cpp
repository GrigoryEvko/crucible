// Negative-compile test.  This file must fail to compile.
//
// A lease names its ring (the lanes of fixy/concurrent/MergeRing.h), so a
// lease that outlives its ring reaches dead storage.  The ring ends with the
// Box that holds it, and the lease is used after that end.
//
// Expected diagnostic: the rule view-escape refuses the use of the borrow of
// the ring in the lease after the end of the scope of its owner.

#include <fixy/concurrent/MergeRing.h>

#include <fixy/Core.h>
#include <foundation/effects/Effect.h>

#include <utility>

namespace {

namespace cc = ::fixy::concurrent;

struct Owner final {};

using Ring = cc::MergeRing<int, cc::LaneCells{8}, cc::LaneCount{2}, Owner>;

[[maybe_unused]] void use_the_lease_after_its_ring() noexcept {
    ::fixy::Box<Ring> ring = ::fixy::mint_box<Ring>(::foundation::effects::testing::test().alloc);
    Ring::LaneLease const lease =
        ring->claim_lane(::foundation::effects::testing::test().nondet).expect("a ring of two lanes has a free lane");
    { ::fixy::Box<Ring> const ended = std::move(ring); }
    static_cast<void>(lease.lane());
}

}  // namespace

int main() { return 0; }
