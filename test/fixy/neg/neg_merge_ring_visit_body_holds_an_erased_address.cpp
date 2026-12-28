// Negative-compile test.  This file must fail to compile.
//
// An ErasedAddress hides the type of its object, so no gate sees that a thunk can pop
// from the ring of the visit through it (the erased object of foundation/core/Frame.h
// and the pop inside a visit of fixy/concurrent/SpscRing.h).
//
// Expected diagnostic: the body fails the gate of the erased objects.

#include <fixy/concurrent/MergeRing.h>

#include <foundation/core/CallRef.h>
#include <foundation/core/Region.h>
#include <foundation/effects/Effect.h>

#include <cstddef>
#include <cstdint>

namespace {

namespace cc = ::fixy::concurrent;

struct Owner final {};

using Ring = cc::MergeRing<std::uint64_t, cc::LaneCells{8}, cc::LaneCount{2}, Owner>;
using Hidden = ::foundation::core::ErasedAddress;

[[maybe_unused]] std::size_t pop_in_the_body(Ring& ring, Ring::ConsumerProof const& proof,
                                             ::foundation::effects::cap::Nondet nondet, Hidden const& hidden) noexcept {
    return ring.try_visit(proof, nondet, [&hidden](::foundation::core::View<std::uint64_t const> /*items*/) noexcept {
        static_cast<void>(hidden);
    });
}

}  // namespace

int main() { return 0; }
