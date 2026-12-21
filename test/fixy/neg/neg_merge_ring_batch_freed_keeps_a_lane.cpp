// Negative-compile test.  This file must fail to compile.
//
// try_pop_batch_freeing of a merge ring calls freed with the index of a lane,
// a local of the door, as try_pop_freeing does.  A callable that takes the
// index by reference and captures an Option of a View by reference could keep
// a borrow of that local there, and the caller could read it after the batch.
// The batch refuses such a callable (LentArmStoresNoBorrow of
// foundation/core/Choice.h).
//
// Expected diagnostic: try_pop_batch_freeing has no candidate, and the failed
// constraint names the gate.

#include <fixy/concurrent/MergeRing.h>

#include <foundation/core/Choice.h>
#include <foundation/core/Region.h>
#include <foundation/effects/Effect.h>

#include <cstddef>
#include <cstdint>
#include <utility>

namespace {

namespace cc = ::fixy::concurrent;

struct Owner final {};
struct RunBrand final {};

using Ring = cc::MergeRing<std::uint64_t, cc::LaneCells{8}, cc::LaneCount{2}, Owner>;
using Run = ::foundation::core::ViewMut<std::uint64_t, RunBrand>;

[[maybe_unused]] std::size_t receive_batch(Ring& ring, Ring::ConsumerProof const& proof,
                                           ::foundation::effects::cap::Nondet nondet, Run run) noexcept {
    ::foundation::core::Option<::foundation::core::View<int const>> kept{::foundation::core::none};
    return ring.try_pop_batch_freeing(proof, nondet, std::move(run), [&kept](Ring::lane_index const& lane) noexcept {
        static_cast<void>(lane);
        static_cast<void>(kept.is_some());
    });
}

}  // namespace

int main() { return 0; }
