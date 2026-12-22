// Negative-compile test.  This file must fail to compile.
//
// A visit in place of a merge ring counts its items as taken after its body
// returned.  A body that pops from the same ring would take the same items a
// second time, and its publish would free cells that the outer body still
// reads.  So the body reaches no writer of the ring (SpscRunBody of
// fixy/concurrent/SpscRing.h).
//
// Expected diagnostic: the body fails the writer gate of the ring.

#include <fixy/concurrent/MergeRing.h>

#include <foundation/core/Region.h>
#include <foundation/effects/Effect.h>

#include <cstdint>

namespace {

namespace cc = ::fixy::concurrent;

struct Owner final {};

using Ring = cc::MergeRing<std::uint64_t, cc::LaneCells{8}, cc::LaneCount{2}, Owner>;

[[maybe_unused]] bool pop_in_the_body(Ring& ring, Ring::ConsumerProof const& proof,
                                      ::foundation::effects::cap::Nondet nondet) noexcept {
    bool has_popped = false;
    static_cast<void>(ring.try_visit(
        proof, nondet, [&ring, &proof, &has_popped, nondet](::foundation::core::View<std::uint64_t const>) noexcept {
            has_popped = ring.try_pop(proof, nondet).is_some();
        }));
    return has_popped;
}

}  // namespace

int main() { return 0; }
