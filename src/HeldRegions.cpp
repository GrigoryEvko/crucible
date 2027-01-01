// The bodies of the doors of the table of leases of the foreground
// (crucible/HeldRegions.h) and of the region cache (crucible/RegionCache.h).
//
// Each door is on a cold path: a change of a holder of the producer thread, or
// the read of the cells for a sweep of the publish stage.  So a unit that
// includes the two headers compiles none of them, and the walk of the table
// and the publish of the cells have one copy in the library.

#include <crucible/HeldRegionWords.h>
#include <crucible/HeldRegions.h>
#include <crucible/RegionCache.h>

#include <fixy/Core.h>

namespace crucible {

// The words of the cells leave the table here with the tag of the region
// store, one of the two crossings of the word (the word of the region store).
// write_cells_ counts at most CAP words, one for each lease of the table of CAP
// slots, so no word of a write stands past the last position, and the gate of
// each position by the count loses no word.
::fixy::Option<HeldRegions::Read> HeldRegions::CellReader::try_read(HeldRegions const& held) noexcept {
    return held.cells_.try_load().match(
        [](CellWords cells) noexcept {
            return ::fixy::Option<Read>::some(Read{
                .words = ::fixy::fill_list<CAP>(
                    [&cells](::fixy::Index<CAP> position) noexcept -> ::fixy::Option<BackgroundThread::RegionWord> {
                        if (position.raw() >= cells.count) return ::fixy::none;
                        return ::fixy::some(BackgroundThread::RegionWord{cells.words.at(position).word.raw()});
                    }),
                .generation = cells.generation});
        },
        [] noexcept { return ::fixy::Option<Read>{::fixy::none}; });
}

void HeldRegions::hold_new(Holder& holder, Origin const& origin,
                           DagRef<RegionNode const> region CRUCIBLE_LIFETIMEBOUND) noexcept {
    replace_(holder, ::fixy::some(insert_(origin, region)));
}

void HeldRegions::hold_new(Holder& holder, LoadSlot slot,
                           DagRef<RegionNode const> region CRUCIBLE_LIFETIMEBOUND) noexcept {
    const Lease lease{.origin = ::fixy::OneOf<HeldStoreWord, LoadSlot>{slot}, .region = region};
    replace_(holder, ::fixy::some(insert_lease_(lease)));
}

void HeldRegions::hold(Holder& holder, Holder const& source) noexcept { replace_(holder, lease_again_(source.lease_)); }

void HeldRegions::drop(Holder& holder) noexcept { replace_(holder, ::fixy::none); }

ConstRegionLink HeldRegions::region_of(Holder const& holder) const noexcept { return region_of_(holder.lease_); }

bool HeldRegions::names_load(LoadSlot slot) const noexcept {
    bool is_named = false;
    leases_.for_each_value([slot, &is_named](Lease const& lease) noexcept {
        lease.origin.match([](HeldStoreWord) noexcept {},
                           [slot, &is_named](LoadSlot named) noexcept { is_named = is_named || named == slot; });
    });
    return is_named;
}

uint32_t HeldRegions::lease_count() const noexcept {
    return ::fixy::narrow<uint32_t>(leases_.size()).expect("the table holds at most CAP leases");
}

// The word of the origin enters the table here with no tag of the region
// store.  CellReader::try_read below is the other crossing of the word (the
// word of the region store).
HeldRegions::LeaseKey HeldRegions::insert_(Origin const& origin,
                                           DagRef<RegionNode const> region CRUCIBLE_LIFETIMEBOUND) noexcept {
    using Stored = ::fixy::OneOf<HeldStoreWord, LoadSlot>;
    const Stored stored = origin.place_.match(
        [](BackgroundThread::RegionWord word) noexcept { return Stored{HeldStoreWord{word.raw()}}; },
        [](LoadSlot slot) noexcept { return Stored{slot}; });
    return insert_lease_(Lease{.origin = stored, .region = region});
}

// Each holder and each entry of the cache holds at most one lease, so a full
// table is a defect of the holders, and the process ends.
HeldRegions::LeaseKey HeldRegions::insert_lease_(Lease lease CRUCIBLE_LIFETIMEBOUND) noexcept {
    const LeaseKey key = leases_.insert(lease).expect(
        "the table of leases is full: each holder holds at most one lease, and the table has one slot more for the "
        "new lease of a holder before it ends its old lease");
    write_cells_();
    return key;
}

::fixy::Option<HeldRegions::LeaseKey> HeldRegions::lease_again_(::fixy::Option<LeaseKey> source) noexcept {
    return source.match(
        [this](LeaseKey key) noexcept {
            const Lease copied = *leases_.get(key).expect(
                "the source of a second lease holds a lease of this table: a holder of a different table, or a key "
                "that a key door of the cache ended before, holds none");
            return ::fixy::Option<LeaseKey>::some(insert_lease_(copied));
        },
        [] noexcept { return ::fixy::Option<LeaseKey>{::fixy::none}; });
}

::fixy::Option<HeldRegions::LeaseKey> HeldRegions::lease_again_(Holder const& source) noexcept {
    return lease_again_(source.lease_);
}

// The fatal invariant of the end of a lease.  A holder of this table holds a
// key of a live lease, because only the doors of the table change it, and
// each door ends the lease that it replaces one time.  The guard of a replay
// context is a private holder of the context, and the context reads the
// region of its lease with no compare.  A body that ends the table while the
// context lives does not compile: the context holds a Ref of its table, and
// the live check ends that borrow at the end of the table.  The routes that no
// type refuses come through a different body: a holder of a different table,
// which can bind to these doors, and a key door of the cache that ends one key
// two times.  Each such route gives a key that names no lease of this table,
// and the process ends here before a holder can name an ended region.
void HeldRegions::end_(::fixy::Option<LeaseKey> key) noexcept {
    key.match(
        [this](LeaseKey ended) noexcept {
            static_cast<void>(leases_.remove(ended).expect(
                "the end of a lease names a lease of this table: a holder of a different table, or a key that a "
                "key door of the cache ended before, names none"));
            write_cells_();
        },
        [] noexcept {});
}

ConstRegionLink HeldRegions::region_of_(::fixy::Option<LeaseKey> key) const noexcept {
    return key.match(
        [this](LeaseKey found) noexcept {
            const auto lease = leases_.get(found);
            return lease.match([](auto const& held) noexcept { return ConstRegionLink::some(held->region); },
                               [] noexcept -> ConstRegionLink { return ::fixy::none; });
        },
        [] noexcept -> ConstRegionLink { return ::fixy::none; });
}

void HeldRegions::replace_(Holder& holder, ::fixy::Option<LeaseKey> key) noexcept {
    const ::fixy::Option<LeaseKey> old = holder.lease_;
    holder.lease_ = key;
    end_(old);
}

void HeldRegions::write_cells_() noexcept {
    CellWords cells{.words = {}, .count = 0, .generation = cells_.version() + 1};
    leases_.for_each_value([&cells](Lease const& lease) noexcept {
        lease.origin.match(
            [&cells](HeldStoreWord word) noexcept {
                cells.words.set(::fixy::Index<CAP>::check(cells.count).expect("the table holds at most CAP leases"),
                                HeldCellWord{word});
                ++cells.count;
            },
            [](LoadSlot) noexcept {});
    });
    cells_.publish(CellsWriter{}, cells);
}

void RegionCache::insert(HeldRegions& held, HeldRegions::Holder const& source) {
    for (const DagRef<RegionNode const> region : held.region_of(source)) {
        if (holds_hash_(region->content_hash)) return;
        add_entry_(held, held.lease_again_(source), region->content_hash);
    }
}

void RegionCache::insert(HeldRegions& held, HeldRegions::Origin const& origin,
                         DagRef<RegionNode const> region CRUCIBLE_LIFETIMEBOUND) {
    if (holds_hash_(region->content_hash)) return;
    add_entry_(held, ::fixy::some(held.insert_(origin, region)), region->content_hash);
}

bool RegionCache::insert_beside(HeldRegions& held, HeldRegions::Holder const& source,
                                ::fixy::View<const ContentHash> waited) {
    // Most models wait for no region, and the hash of such a wait is zero, which
    // no entry holds.  So one walk over the waits marks the entries, and it
    // compares only the hash of a real wait with them.
    ::fixy::FixedArray<bool, CAP> is_waited{};
    const auto mark_waited = [this, waited, &is_waited]() noexcept {
        for (ContentHash const wanted : waited) {
            if (!wanted) continue;
            for (const Slot slot : ::fixy::IndexRange<CAP>{})
                if (content_hashes_.at(slot) == wanted) is_waited.set(slot, true);
        }
    };
    for (const DagRef<RegionNode const> region : held.region_of(source)) {
        const ContentHash hash = region->content_hash;
        if (holds_hash_(hash)) return true;
        if (count_.get() == CAP) mark_waited();
        if (count_.get() < CAP || !is_waited.at(prove_slot_(head_.index()))) {
            add_entry_(held, held.lease_again_(source), hash);
            return true;
        }
        for (uint32_t age = CAP - 1; age > 0; --age) {
            const Slot slot = prove_slot_(head_.index_back(age - 1));
            if (is_waited.at(slot)) continue;
            put_entry_(held, slot, held.lease_again_(source), hash);
            return true;
        }
        return false;
    }
    return true;
}

void RegionCache::drop(HeldRegions& held, ContentHash hash) {
    for (const Slot slot : find(hash))
        put_entry_(held, slot, ::fixy::none, ContentHash{});
}

::fixy::Option<RegionCache::Slot> RegionCache::find_alternate(HeldRegions const& held, uint32_t pos, SchemaHash schema,
                                                              ShapeHash shape, ConstRegionLink exclude) const {
    for (uint32_t i = 0; i < count_.get(); i++) {
        const Slot slot = prove_slot_(head_.index_back(i));
        const ConstRegionLink candidate = region_of(held, slot);
        if (::fixy::same_target(candidate, exclude)) continue;
        const bool is_match =
            candidate.is_some_and([pos, schema, shape](DagRef<const RegionNode> const& region) noexcept {
                return region->plan.is_some() && pos < region->num_ops() && region->op_at(pos).schema_hash == schema
                    && region->op_at(pos).shape_hash == shape;
            });
        if (is_match) return ::fixy::some(slot);
    }
    return ::fixy::none;
}

::fixy::Option<RegionCache::Slot> RegionCache::find(ContentHash hash) const {
    for (uint32_t i = 0; i < count_.get(); i++) {
        const Slot slot = prove_slot_(head_.index_back(i));
        // A dropped entry has no lease.
        if (content_hashes_.at(slot) == hash && leases_.at(slot).is_some()) return ::fixy::some(slot);
    }
    return ::fixy::none;
}

ConstRegionLink RegionCache::region_of(HeldRegions const& held, Slot slot) const {
    return held.region_of_(leases_.at(slot));
}

void RegionCache::lend(HeldRegions& held, Slot slot, HeldRegions::Holder& holder) const {
    held.replace_(holder, held.lease_again_(leases_.at(slot)));
}

ConstRegionLink RegionCache::region_at(HeldRegions const& held, uint32_t age) const {
    if (age >= count_.get()) return ::fixy::none;
    return region_of(held, prove_slot_(head_.index_back(age)));
}

bool RegionCache::holds_hash_(ContentHash hash) const noexcept {
    for (uint32_t i = 0; i < count_.get(); i++) {
        if (content_hashes_.at(prove_slot_(head_.index_back(i))) == hash) return true;
    }
    return false;
}

void RegionCache::put_entry_(HeldRegions& held, Slot slot, ::fixy::Option<HeldRegions::LeaseKey> key,
                             ContentHash hash) noexcept {
    held.end_(leases_.exchange(slot, key));
    content_hashes_.set(slot, hash);
}

void RegionCache::add_entry_(HeldRegions& held, ::fixy::Option<HeldRegions::LeaseKey> key, ContentHash hash) noexcept {
    put_entry_(held, prove_slot_(head_.index()), key, hash);
    head_.advance();
    // The counter does not saturate on its own. Its increment carries a
    // precondition that the value is below the bound, so this guard is
    // what keeps a full cache from tripping it.
    if (count_.get() < CAP) count_.bump();
}

}  // namespace crucible
