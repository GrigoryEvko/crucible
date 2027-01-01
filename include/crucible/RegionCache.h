#pragma once

// Holds the regions compiled for earlier shapes so that a shape change can
// switch to a matching one instead of recording a whole iteration again. The
// switch can happen at any op position, not only at an iteration boundary.
//
// Nothing here is thread-safe. Every entry point runs on the foreground
// thread, and each carries the attribute that tells a thread-safety analyzer
// so. A new entry point has to carry it too, or the analyzer demands a lock
// this class deliberately does not have.
//
// The bodies of the doors are in src/HeldRegions.cpp, beside the doors of the
// table of leases.  Each door is on a cold path of the producer thread.

#include <crucible/HeldRegions.h>
#include <crucible/MerkleDag.h>
#include <fixy/Core.h>
#include <fixy/Mutation.h>
#include <foundation/Platform.h>

#include <cstdint>

#ifndef CRUCIBLE_NO_THREAD_SAFETY
#error "CRUCIBLE_NO_THREAD_SAFETY must be defined before this header: every \
public RegionCache method needs it to compile under a thread-safety analyzer."
#endif

namespace crucible {

struct RegionCache {
    static constexpr uint32_t CAP = 8;
    static_assert((CAP & (CAP - 1)) == 0, "CAP must be a power of 2");

    // The slot of an entry.
    using Slot = ::fixy::Index<CAP>;

    RegionCache() = default;
    RegionCache(const RegionCache&) = delete("embedded in Vigil; no reason to copy");
    RegionCache& operator=(const RegionCache&) = delete("embedded in Vigil; no reason to copy");
    RegionCache(RegionCache&&) = delete("embedded in Vigil; no reason to move");
    RegionCache& operator=(RegionCache&&) = delete("embedded in Vigil; no reason to move");

    // Takes a second lease of the region of source for a new entry.  A region
    // of a content hash that the cache holds already takes no second slot.  A
    // full cache drops its oldest entry: the new entry takes its lease before
    // the oldest entry ends its lease (the life of a region of
    // crucible/HeldRegions.h).  A source with no lease adds nothing.
    [[gnu::cold]] void insert(HeldRegions& held, HeldRegions::Holder const& source) CRUCIBLE_NO_THREAD_SAFETY;

    // Takes a lease of a region that no holder holds, such as a stale region
    // of the publication slot, for a new entry, as insert above does.  The
    // origin names the word of the region store (crucible/HeldRegionWords.h).
    [[gnu::cold]] void insert(HeldRegions& held, HeldRegions::Origin const& origin,
                              DagRef<RegionNode const> region CRUCIBLE_LIFETIMEBOUND) CRUCIBLE_NO_THREAD_SAFETY;

    // Takes a second lease of the region of source for a new entry, as insert
    // does, and keeps each entry whose content hash is among waited: a full
    // cache drops its oldest other entry.  A hash of zero in waited names no
    // region.  Gives false, and adds nothing, when each entry is among waited.
    // Complexity: O(the count of waited), and CAP for each hash that is not zero.
    [[nodiscard, gnu::cold]] bool insert_beside(HeldRegions& held, HeldRegions::Holder const& source,
                                                ::fixy::View<const ContentHash> waited) CRUCIBLE_NO_THREAD_SAFETY;

    // Ends the lease of the entry of a content hash, such as a region whose ops the
    // program still runs on other storages (Vigil::handle_divergence_).  The place of the
    // entry stays empty until the ring comes to it, so the count does not change.  Does
    // nothing for a hash that no entry holds.  Complexity: O(CAP).
    [[gnu::cold]] void drop(HeldRegions& held, ContentHash hash) CRUCIBLE_NO_THREAD_SAFETY;

    // The excluded region is the one that just diverged. The scan runs from
    // the most recently inserted entry backwards, because a shape that
    // matched recently is the one most likely to match again.
    //
    // A region is eligible only once it carries a memory plan, because
    // switching to one without a plan cannot put the context into compiled
    // mode: CrucibleContext::activate returns false on a region with no plan.  The scan
    // reads the plan, the op count and the ops off the region itself, and
    // not off a snapshot of the insert.  So a region whose plan is built
    // after it was cached becomes eligible on its own.
    //
    // The result is the slot of the entry: with_region reads its region, and
    // lend gives a holder, such as the guard of a replay context, a second
    // lease of it.
    [[nodiscard]] ::fixy::Option<Slot> find_alternate(HeldRegions const& held, uint32_t pos, SchemaHash schema,
                                                      ShapeHash shape, ConstRegionLink exclude = {}) const
        CRUCIBLE_NO_THREAD_SAFETY;

    // The slot of the entry of a content hash, or none.
    [[nodiscard]] ::fixy::Option<Slot> find(ContentHash hash) const CRUCIBLE_NO_THREAD_SAFETY;

    // Lends the region of the entry of a slot to body, and gives the result of
    // body, or none for a slot that holds no entry.  No link of the region
    // leaves the call (the read of a region of crucible/HeldRegions.h).
    // Complexity: two compares and the body.
    template <class Body>
        requires RegionReadBody<Body>
    [[nodiscard]] RegionReadAnswer<Body> with_region(HeldRegions const& held, Slot slot, Body&& body) const
        CRUCIBLE_NO_THREAD_SAFETY {
        return held.with_lease_(leases_.at(slot), static_cast<Body&&>(body));
    }
    template <class Body>
        requires(!RegionReadBody<Body>)
    void with_region(HeldRegions const&, Slot, Body&&) const =
        delete("a body of with_region reads the region in the call: it throws nothing, its result holds no borrow, and "
               "it stores no borrow outside, so no link of the region outlives the lease");

    // The holder takes a second lease of the region of the entry of a slot,
    // and then ends its old lease.  Complexity: O(HeldRegions::CAP).
    [[gnu::cold]] void lend(HeldRegions& held, Slot slot, HeldRegions::Holder& holder) const CRUCIBLE_NO_THREAD_SAFETY;

    [[nodiscard]] uint32_t size() const { return count_.get(); }
    [[nodiscard]] bool empty() const { return count_.get() == 0; }

private:
    // The replay context reads the region of an entry for the switch of a
    // region, and keeps its plan while the guard takes a lease of it (the read
    // of a region of crucible/HeldRegions.h).
    friend struct CrucibleContext;

    // The region of the entry of a slot, or none for a slot that holds no
    // entry.  Complexity: two compares.
    [[nodiscard]] ConstRegionLink region_of(HeldRegions const& held, Slot slot) const CRUCIBLE_NO_THREAD_SAFETY;

    // The region of the entry of the given age, where age 0 is the newest
    // entry, or none past the count.
    [[nodiscard]] ConstRegionLink region_at(HeldRegions const& held, uint32_t age) const CRUCIBLE_NO_THREAD_SAFETY;

    // The slot of a masked cursor.  The mask of the cursor keeps it below
    // CAP, so the optimizer removes the check.
    [[nodiscard]] static Slot prove_slot_(uint32_t masked) noexcept {
        return Slot::check(masked).expect("a masked cursor of the region cache is below CAP");
    }

    // True when an entry holds a region of the hash.
    [[nodiscard]] bool holds_hash_(ContentHash hash) const noexcept;

    // Puts the lease of key in the entry of a slot, and then ends the lease of
    // the entry that the slot held before.
    void put_entry_(HeldRegions& held, Slot slot, ::fixy::Option<HeldRegions::LeaseKey> key, ContentHash hash) noexcept;

    // Puts the lease of key in the entry at the head, which is the oldest one
    // of a full cache, and makes it the newest entry.
    void add_entry_(HeldRegions& held, ::fixy::Option<HeldRegions::LeaseKey> key, ContentHash hash) noexcept;

    // One array per field rather than one array of records, so that the
    // dedup scan of an insert and the scan of find read only the hashes.
    //
    // The region store of the pipeline owns each region of a pipeline, and
    // the Vigil owns each loaded region.  An entry holds the key of a lease of
    // the table of the foreground (crucible/HeldRegions.h), so the sweep of
    // the store keeps each region that an entry names.  The keys are private,
    // and only the key doors of the table change their leases.
    ::fixy::FixedArray<::fixy::Option<HeldRegions::LeaseKey>, CAP> leases_{};
    ::fixy::FixedArray<ContentHash, CAP> content_hashes_{};

    // A free-running counter. index() is the next slot to write and
    // index_back(i) is the i-th most recently written one.
    ::fixy::Cyclic<uint32_t, CAP> head_{};
    ::fixy::BoundedMonotonic<uint32_t, CAP> count_ = ::fixy::mint_bounded_monotonic<uint32_t, CAP>(0u);
};

}  // namespace crucible
