// Negative-compile test.  This file must fail to compile.
//
// The batch push of a lease of a merge ring keeps the items that the lane did
// not take in the View of its caller (try_push_batch of
// fixy/concurrent/MergeRing.h).  A push of that View again then sends only the
// rest.  A temporary View ends with the call, so the caller could not read the
// rest, and a push of the whole batch again would send items two times.  The
// door takes the View by a reference that a temporary does not bind to.
//
// Expected diagnostic: a temporary View does not bind to the reference.

#include <fixy/concurrent/MergeRing.h>

#include <foundation/core/Array.h>

#include <cstddef>
#include <cstdint>

namespace {

namespace cc = ::fixy::concurrent;

struct Owner final {};

using Ring = cc::MergeRing<std::uint64_t, cc::LaneCells{8}, cc::LaneCount{2}, Owner>;

[[maybe_unused]] std::size_t push_all(Ring::LaneLease& lease,
                                      ::foundation::core::FixedArray<std::uint64_t, 4> const& batch) noexcept {
    return lease.try_push_batch(batch.view());
}

}  // namespace

int main() { return 0; }
