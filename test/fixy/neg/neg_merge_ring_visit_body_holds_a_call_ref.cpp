// Negative-compile test.  This file must fail to compile.
//
// A CallRef erases its callable, so no gate sees that the call pops from the ring of
// the visit (the erased object of foundation/core/Frame.h and the pop inside a visit of
// fixy/concurrent/SpscRing.h).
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
using Pop = ::foundation::core::CallRef<void() noexcept>;

[[maybe_unused]] std::size_t pop_in_the_body(Ring& ring, Ring::ConsumerProof const& proof,
                                             ::foundation::effects::cap::Nondet nondet, Pop const& pop) noexcept {
    return ring.try_visit(proof, nondet,
                          [&pop](::foundation::core::View<std::uint64_t const> /*items*/) noexcept { pop(); });
}

}  // namespace

int main() { return 0; }
