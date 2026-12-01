// The bodies of the doors of the table of leases of the foreground
// (crucible/HeldRegions.h) and of the region cache (crucible/RegionCache.h).
//
// Each door is on a cold path: a change of a holder of the producer thread, or
// the read of the cells for a sweep of the publish stage.  So a unit that
// includes the two headers compiles none of them, and the walk of the table
// and the publish of the cells have one copy in the library.

#include <crucible/HeldRegions.h>
#include <crucible/RegionCache.h>

#include <fixy/Core.h>

namespace crucible {

::fixy::Option<HeldRegions::Read> HeldRegions::try_read() const noexcept { return cells_.try_load(); }

void HeldRegions::hold_new(Holder& holder, Origin origin, DagRef<RegionNode const> region) noexcept {
    replace_(holder, ::fixy::some(insert_(Lease{.origin = origin, .region = region})));
}

void HeldRegions::hold(Holder& holder, Holder const& source) noexcept { replace_(holder, lease_again_(source.lease_)); }

void HeldRegions::drop(Holder& holder) noexcept { replace_(holder, ::fixy::none); }

ConstRegionLink HeldRegions::region_of(Holder const& holder) const noexcept { return region_of_(holder.lease_); }

bool HeldRegions::names_load(LoadSlot slot) const noexcept {
    bool is_named = false;
    leases_.for_each_value([slot, &is_named](Lease const& lease) noexcept {
        lease.origin.match([](RegionWord) noexcept {},
                           [slot, &is_named](LoadSlot named) noexcept { is_named = is_named || named == slot; });
    });
    return is_named;
}

uint32_t HeldRegions::lease_count() const noexcept {
    return ::fixy::narrow<uint32_t>(leases_.size()).expect("the table holds at most CAP leases");
}

// Each holder and each entry of the cache holds at most one lease, so a full
// table is a defect of the holders, and the process ends.
HeldRegions::LeaseKey HeldRegions::insert_(Lease lease) noexcept {
    const LeaseKey key = leases_.insert(lease).expect(
        "the table of leases is full: each holder holds at most one lease, and the table has one slot more for the "
        "new lease of a holder before it ends its old lease");
    write_cells_();
    return key;
}

::fixy::Option<HeldRegions::LeaseKey> HeldRegions::lease_again_(::fixy::Option<LeaseKey> source) noexcept {
    return source.match(
        [this](LeaseKey key) noexcept {
            const Lease copied = *leases_.get(key).expect("a holder holds a lease of the table");
            return ::fixy::Option<LeaseKey>::some(insert_(copied));
        },
        [] noexcept { return ::fixy::Option<LeaseKey>{::fixy::none}; });
}

::fixy::Option<HeldRegions::LeaseKey> HeldRegions::lease_again_(Holder const& source) noexcept {
    return lease_again_(source.lease_);
}

void HeldRegions::end_(::fixy::Option<LeaseKey> key) noexcept {
    key.match(
        [this](LeaseKey ended) noexcept {
            static_cast<void>(leases_.remove(ended).expect("a holder holds a lease of the table"));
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
    Read read{.words = {}, .count = 0, .generation = cells_.version() + 1};
    leases_.for_each_value([&read](Lease const& lease) noexcept {
        lease.origin.match(
            [&read](RegionWord word) noexcept {
                read.words.set(::fixy::Index<CAP>::check(read.count).expect("the table holds at most CAP leases"),
                               CellWord{word});
                ++read.count;
            },
            [](LoadSlot) noexcept {});
    });
    cells_.publish(CellsWriter{}, read);
}

void RegionCache::insert(HeldRegions& held, HeldRegions::Holder const& source) {
    for (const DagRef<RegionNode const> region : held.region_of(source)) {
        if (holds_hash_(region->content_hash)) return;
        add_entry_(held, held.lease_again_(source), region->content_hash);
    }
}

void RegionCache::insert(HeldRegions& held, HeldRegions::Origin origin, DagRef<RegionNode const> region) {
    if (holds_hash_(region->content_hash)) return;
    add_entry_(held, ::fixy::some(held.insert_(HeldRegions::Lease{.origin = origin, .region = region})),
               region->content_hash);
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
        if (content_hashes_.at(slot) == hash) return ::fixy::some(slot);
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

void RegionCache::add_entry_(HeldRegions& held, ::fixy::Option<HeldRegions::LeaseKey> key, ContentHash hash) noexcept {
    const Slot slot = prove_slot_(head_.index());
    held.end_(leases_.exchange(slot, key));
    content_hashes_.set(slot, hash);
    head_.advance();
    // The counter does not saturate on its own. Its increment carries a
    // precondition that the value is below the bound, so this guard is
    // what keeps a full cache from tripping it.
    if (count_.get() < CAP) count_.bump();
}

}  // namespace crucible
