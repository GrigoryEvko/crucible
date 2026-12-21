// Negative-compile test.  This file must fail to compile.
//
// A batch receive of a merge ring is a merge, as a single pop is: which lane
// holds an item when the walk of the consumer reaches it depends on the
// schedule.  So the batch takes the bare tag of Nondet, and a batch with the
// proof of the consumer and no tag does not compile.
//
// Expected diagnostic: try_pop_batch has no candidate with two arguments.

#include <fixy/concurrent/MergeRing.h>

#include <foundation/core/Region.h>

#include <cstddef>
#include <cstdint>
#include <utility>

namespace {

namespace cc = ::fixy::concurrent;

struct Owner final {};
struct RunBrand final {};

using Ring = cc::MergeRing<std::uint64_t, cc::LaneCells{8}, cc::LaneCount{2}, Owner>;
using Run = ::foundation::core::ViewMut<std::uint64_t, RunBrand>;

[[maybe_unused]] std::size_t receive_batch(Ring& ring, Ring::ConsumerProof const& proof, Run run) noexcept {
    return ring.try_pop_batch(proof, std::move(run));
}

}  // namespace

int main() { return 0; }
