#pragma once

// The table of leases of a replay context of a test.
//
// A context binds its table of leases at its construction, and it activates
// only a region that a lease of the table holds (crucible/HeldRegions.h).  A
// test of the context alone leases its region as the region of a load: that
// origin names no word of the region store, which such a test has no store for.
//
// The context holds a loan of its table, as a mutable borrow does.  The doors
// that change the table have no body in a unit of a test, so the live check
// reads each call of them as a possible end of the table, and a use of the
// context after it does not compile.  So a test takes each lease and each
// entry of a cache before it builds the context, and it reads the table only
// through const doors while the context lives.  The rig stands before the
// context, so the table ends after the context.

#include <crucible/CrucibleContext.h>
#include <crucible/HeldRegions.h>
#include <crucible/MerkleDag.h>
#include <fixy/Core.h>
#include <foundation/effects/Effect.h>

namespace crucible::test {

// The holder takes a lease of region as the region of a load, and then ends
// its old lease.
inline void lease_region(HeldRegions& held, HeldRegions::Holder& holder, DagRef<RegionNode const> region) noexcept {
    held.hold_new(holder, HeldRegions::LoadSlot::check(0).expect("the first slot of a load"), region);
}

// True when the lease of holder holds region.  The table reads the region in
// the body that lends it, so no link of the region leaves the call.
[[nodiscard]] inline bool leases_region(HeldRegions const& held, HeldRegions::Holder const& holder,
                                        DagRef<RegionNode const> region) noexcept {
    return held
        .with_region(holder,
                     [region](RegionNode const& leased) noexcept {
                         return ::fixy::same_target(::fixy::some(::fixy::to(leased)), ::fixy::some(region));
                     })
        .value_or(false);
}

// True when the context replays region: the lease of its guard holds it.
[[nodiscard]] inline bool replays_region(CrucibleContext const& context, DagRef<RegionNode const> region) noexcept {
    return context
        .with_active_region([region](RegionNode const& active) noexcept {
            return ::fixy::same_target(::fixy::some(::fixy::to(active)), ::fixy::some(region));
        })
        .value_or(false);
}

// True when the context holds no region: it records.
[[nodiscard]] inline bool holds_no_region(CrucibleContext const& context) noexcept {
    return context.with_active_region([](RegionNode const&) noexcept {}).is_none();
}

// The proof that the pool of the context is backed.  The host of a test has room
// for the block, but for a test of the refusal, which calls the door itself.
[[nodiscard]] inline PoolAllocator::BackedView back_pool(CrucibleContext& context CRUCIBLE_LIFETIMEBOUND) noexcept {
    return context.back_pool().expect("the host gives the block of the pool");
}
PoolAllocator::BackedView back_pool(CrucibleContext&&) =
    delete("a temporary context releases its pool at the end of the statement. Use a context that has a name");

// The proof in a compiled scope, whose test backed the pool before it.
[[nodiscard]] inline PoolAllocator::BackedView backed_pool_of(CompiledScope const& scope
                                                              CRUCIBLE_LIFETIMEBOUND) noexcept {
    return scope.backed_view().expect("the test backs the pool before the scope");
}
PoolAllocator::BackedView backed_pool_of(CompiledScope const&&) =
    delete("the reference names the scope of a body, and a scope is never a temporary");

// A table of leases and one holder.  The holder leases the region of the
// constructor, or holds no lease.
class LeaseRig final {
public:
    explicit LeaseRig(::foundation::effects::Alloc allocation) noexcept : held{allocation} {}
    LeaseRig(::foundation::effects::Alloc allocation, DagRef<RegionNode const> region) noexcept : held{allocation} {
        lease_region(held, holder_, region);
    }

    LeaseRig(LeaseRig const&) = delete("a context keeps a Ref of the table of the rig");
    LeaseRig& operator=(LeaseRig const&) = delete("a context keeps a Ref of the table of the rig");
    LeaseRig(LeaseRig&&) = delete("a context keeps a Ref of the table of the rig");
    LeaseRig& operator=(LeaseRig&&) = delete("a context keeps a Ref of the table of the rig");
    ~LeaseRig() = default;

    // The holder of the rig, as the source of an activation of a context on
    // the table of the rig.
    [[nodiscard]] HeldRegions::Holder const& source() const noexcept { return holder_; }

    HeldRegions held;

private:
    HeldRegions::Holder holder_{};
};

}  // namespace crucible::test
