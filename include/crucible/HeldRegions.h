#pragma once

// The regions that the foreground of a Vigil holds: a table of leases on the
// producer thread, and the cells of their store words, which the publish stage
// reads for each sweep of the region store.
//
// Leases
//   Each holder of a region on the foreground holds one lease of the table in
//   a Holder.  A lease holds the origin of its region, which is the word of
//   the region in the region store of the pipeline or the slot of a load, and
//   the node of the region.  A Holder has no copy, no move and no assignment,
//   and only the doors of the table change it.  So no holder loses its lease
//   with no end of it, and the table has a slot for each holder.  The key of
//   a lease is a key of a SlotMap, so the key of an ended lease gives no
//   value at a lookup.
//
// Cells
//   Each insert and each remove of a lease writes the cells: the store word of
//   each lease of a region of the pipeline, their count, and the generation of
//   the write.  A lease of a loaded region has no store word.  The cells are
//   an AtomicSnapshot, a sequence lock of one writer, so the publish stage
//   reads the words of one finished write, or none while a write stands open,
//   and it waits for nothing.  Only the doors of the table that change a
//   lease make the proof of the writer, and the owner of the table calls them
//   on its one producer thread.  So the table is the one writer of the cells.
//
// Word of the region store
//   The word of a region in the region store, BackgroundThread::RegionWord,
//   names the member tag of the store, and that tag nests in BackgroundThread.
//   So each type that names the word needs crucible/BackgroundThread.h, the
//   header of the pipeline.  This header does not include it, so a unit that
//   holds a table, a guard or a replay context compiles no part of the
//   pipeline.  A lease and a cell hold the word as a HeldStoreWord, with no
//   tag of the store.  Only two doors of the table cross it: insert_ takes
//   the word of an origin in, and CellReader::try_read gives the words of the
//   cells out.
//   The two typed parts, Origin and Read, are defined in
//   crucible/HeldRegionWords.h, which each caller that names a word includes.
//
// Life of a region
//   The sweep of the region store frees no slot whose store word a cell holds.
//   It frees a region only after a write of the cells that came after the
//   sweep that found the region out of the view of the foreground
//   (BackgroundThread::RegionMarks).  So the foreground keeps two rules:
//   - A holder takes its new lease before it ends its old lease.  An end
//     first gives a write that names neither region, and a sweep at that
//     generation can free the region that the holder takes next.  So the table
//     has one slot more than the holders.
//   - A region that the foreground gets from outside its leases, from the
//     publication slot, a rollback or a load, gets its lease in the first write
//     of the cells after the get.  The write before the get can name no such
//     region, so only a later write tells the sweep about it.
//   The foreground reads a region only while a lease holds it.
//
// Read of a region
//   with_region lends the region of a lease to a body for the time of the call,
//   and the body gives no link of the region out (RegionReadBody of
//   crucible/MerkleDag.h).  No public door gives a link of a region: the plugin
//   reads a link of the DAG as a borrow of its arena and not of the table, so a
//   link kept past the end of its lease would still compile, and the sweep can
//   free its region.  Only the owners of holders read a link, through the
//   private region_of: the replay context keeps the region of its guard beside
//   the guard, and only its own doors set it (crucible/CrucibleContext.h), the
//   engine of the context binds the region of the guard, and the Vigil reads
//   the region of its own holders across the calls of its alignment and of its
//   switch of a region.

#include <crucible/MerkleDag.h>
#include <fixy/Core.h>
#include <fixy/concurrent/AtomicSnapshot.h>
#include <foundation/SoleWriterProof.h>
#include <foundation/effects/Effect.h>

#include <cstdint>

namespace crucible {

// The word of a region in the region store, as the table of leases holds it:
// with no tag of the store (the word of the region store).
struct HeldStoreWordTag final {};
using HeldStoreWord = ::fixy::Id<HeldStoreWordTag, uint64_t>;

// One cell of the table of leases: the store word of a lease, or the word
// zero.  The word zero has the generation zero, which no key has, so it names
// no slot of the store.  It stands outside the table, because a FixedArray
// reads the default value of its element only outside the class of the array.
struct HeldCellWord {
    HeldStoreWord word{0};
};

// The words of one write of the cells of a table of Slots leases: the first
// count words are the store words of the leases, and generation counts the
// writes up to this one.  It stands outside the table, because the snapshot of
// the cells asks if its first value is zero bytes.  A member of the table asks
// before the table is complete, and a nested class has no first value there, so
// the answer would be no.
template <uint32_t Slots>
struct HeldCellWords {
    ::fixy::FixedArray<HeldCellWord, Slots> words{};
    uint64_t count = 0;
    uint64_t generation = 0;
};

class HeldRegions final {
public:
    // The holders of a Vigil: the region of the alignment walk, the guard of
    // the replay context, the region that the producer took last, and each
    // entry of the region cache (RegionCache::CAP).  The check of Vigil.h
    // states the sum.
    static constexpr uint32_t HOLDERS = 11;
    // A slot for each holder, and one for the new lease of a holder before it
    // ends its old lease (the life of a region).
    static constexpr uint32_t CAP = HOLDERS + 1;
    // The arenas of the loads: one for each holder, and one for a new load.
    // The holders name at most HOLDERS loads at a load, so a new load finds a
    // free slot.
    static constexpr uint32_t LOAD_SLOTS = HOLDERS + 1;

    using LoadSlot = ::fixy::Index<LOAD_SLOTS>;

    // Where the region of a lease lives: in the region store of the pipeline,
    // under its word, or in the arena of a load, in its slot.  It names the
    // typed word, so crucible/HeldRegionWords.h defines it (the word of the
    // region store).
    class Origin;
    // The typed words of one write of the cells, and their read
    // CellReader::try_read (crucible/HeldRegionWords.h).
    struct Read;
    struct CellReader;

private:
    // The region of a lease and its origin.
    struct Lease {
        ::fixy::OneOf<HeldStoreWord, LoadSlot> origin;
        DagRef<RegionNode const> region;
    };

    // The words of one write of the cells of this table.
    using CellWords = HeldCellWords<CAP>;

    // The domain of the keys of the leases.
    struct LeaseSlots final {};

public:
    // The member tag of the table of leases (leases_), its one member.
    struct[[= ::foundation::brand::arena_member_brand{}]] LeaseMember final {};

    using LeaseKey = ::fixy::SlotKey<LeaseSlots, LeaseMember>;

    // One holder of a region on the foreground: the key of its lease, or no
    // lease.  Only the doors of the table change it, so a holder never drops
    // a lease that the table still holds.  The test of a lease is one compare
    // of the word of the key (the niche of a SlotKey).
    class Holder final {
    public:
        constexpr Holder() noexcept = default;
        Holder(Holder const&) = delete("a holder ends its lease through the table, so a copy holds a lease that no "
                                       "door ends: take a second lease with HeldRegions::hold");
        Holder& operator=(Holder const&) = delete("a holder ends its lease through the table: change it with "
                                                  "HeldRegions::hold, hold_new or drop");
        Holder(Holder&&) = delete("a holder ends its lease through the table, so a moved holder holds a lease that "
                                  "no door ends");
        Holder& operator=(Holder&&) = delete("a holder ends its lease through the table: change it with "
                                             "HeldRegions::hold, hold_new or drop");
        ~Holder() = default;

        [[nodiscard]] constexpr bool is_held() const noexcept { return lease_.is_some(); }

    private:
        friend class HeldRegions;

        ::fixy::Option<LeaseKey> lease_{};
    };

    // The empty table of CAP slots, in one allocation.
    explicit HeldRegions(::foundation::effects::Alloc allocation) noexcept
        : leases_{::foundation::core::mint_member_slot_map<Lease, LeaseSlots, LeaseMember>(
              allocation, ::fixy::Quantity<::fixy::unit::Element, uint32_t>{CAP})} {}

    // The same table.  The note keeps a refusal of the host, and the table then
    // holds no slot, so its owner must end.
    HeldRegions(::foundation::effects::Alloc allocation, ::fixy::TakeNote& note) noexcept
        : leases_{::foundation::core::mint_member_slot_map<Lease, LeaseSlots, LeaseMember>(
              allocation, ::fixy::Quantity<::fixy::unit::Element, uint32_t>{CAP}, note)} {}

    HeldRegions(HeldRegions const&) = delete("the publish stage reads the cells at one address");
    HeldRegions& operator=(HeldRegions const&) = delete("the publish stage reads the cells at one address");
    HeldRegions(HeldRegions&&) = delete("the publish stage reads the cells at one address");
    HeldRegions& operator=(HeldRegions&&) = delete("the publish stage reads the cells at one address");
    ~HeldRegions() = default;

    // The bodies of the doors below are in src/HeldRegions.cpp.  Each door is
    // on a cold path of the producer thread or of the publish stage, so a
    // unit that includes this header compiles none of them.  The read of the
    // cells names the typed word, so it is CellReader::try_read of
    // crucible/HeldRegionWords.h.

    // The holder takes a lease of the region of origin, and then ends its old
    // lease.  Each end and each take writes the cells.  Complexity: O(CAP).
    [[gnu::cold]] void hold_new(Holder& holder, Origin const& origin,
                                DagRef<RegionNode const> region CRUCIBLE_LIFETIMEBOUND) noexcept;

    // The same for a region in the arena of a load, in its slot.  This origin
    // names no word of the store, so a unit with no word, such as a test of a
    // replay context, leases a region here.  Complexity: O(CAP).
    [[gnu::cold]] void hold_new(Holder& holder, LoadSlot slot,
                                DagRef<RegionNode const> region CRUCIBLE_LIFETIMEBOUND) noexcept;

    // The holder takes a second lease of the region of source, and then ends
    // its old lease.  A source with no lease leaves the holder with no lease.
    // Complexity: O(CAP).
    [[gnu::cold]] void hold(Holder& holder, Holder const& source) noexcept;

    // The holder ends its lease.  A holder with no lease changes nothing.
    // Complexity: O(CAP).
    [[gnu::cold]] void drop(Holder& holder) noexcept;

    // Lends the region of the lease of a holder to body, and gives the result
    // of body, or none for a holder with no lease.  No link of the region
    // leaves the call (the read of a region).  Complexity: two compares and
    // the body.
    template <class Body>
        requires RegionReadBody<Body>
    [[nodiscard]] RegionReadAnswer<Body> with_region(Holder const& holder, Body&& body) const noexcept {
        return with_lease_(holder.lease_, static_cast<Body&&>(body));
    }
    template <class Body>
        requires(!RegionReadBody<Body>)
    void with_region(Holder const&, Body&&) const =
        delete("a body of with_region reads the region in the call: it throws nothing, its result holds no borrow, and "
               "it stores no borrow outside, so no link of the region outlives the lease");

    // True when a lease names the load of the slot.  Complexity: O(CAP).
    [[nodiscard]] bool names_load(LoadSlot slot) const noexcept;

    // The count of the leases.
    [[nodiscard]] uint32_t lease_count() const noexcept;

private:
    // The entries of the region cache hold keys in place of holders, because
    // a holder of an array cannot change in place.  The cache keeps its keys
    // private and changes them only through the key doors below, in the
    // order of the life of a region: the new lease first, then the end of the
    // old one.
    friend struct RegionCache;

    // The owners that keep the region of a holder beside its lease (the read of
    // a region): the replay context keeps the region of its guard, its engine
    // binds that region, and the Vigil reads the region of its walk and of the
    // guard of its context across the calls of its alignment and its switch.
    friend struct CrucibleContext;
    friend struct ReplayEngine;
    friend class Vigil;

    // The region of the lease of a holder, or none for a holder with no
    // lease.  Complexity: two compares.
    [[nodiscard]] ConstRegionLink region_of(Holder const& holder) const noexcept;

    // The role of the one writer of the cells.
    struct CellsRole final {};
    using CellsWriter = ::foundation::SoleWriterProof<HeldRegions, CellsRole>;

    // Puts a lease of the region of origin in a free slot, writes the cells,
    // and gives its key.  The word of the origin crosses into the table here
    // (the word of the region store).
    [[nodiscard, gnu::cold]] LeaseKey insert_(Origin const& origin,
                                              DagRef<RegionNode const> region CRUCIBLE_LIFETIMEBOUND) noexcept;

    // Puts a lease in a free slot, writes the cells, and gives its key.  Each
    // holder and each entry of the cache holds at most one lease, so a full
    // table is a defect of the holders, and the process ends.
    [[nodiscard, gnu::cold]] LeaseKey insert_lease_(Lease lease CRUCIBLE_LIFETIMEBOUND) noexcept;

    // A second lease of the region of source, or none for none.
    [[nodiscard, gnu::cold]] ::fixy::Option<LeaseKey> lease_again_(::fixy::Option<LeaseKey> source) noexcept;
    [[nodiscard, gnu::cold]] ::fixy::Option<LeaseKey> lease_again_(Holder const& source) noexcept;

    // Ends the lease of key, and writes the cells.  None ends nothing.
    [[gnu::cold]] void end_(::fixy::Option<LeaseKey> key) noexcept;

    // The region of the lease of key, or none.
    [[nodiscard]] ConstRegionLink region_of_(::fixy::Option<LeaseKey> key) const noexcept;

    // Lends the region of the lease of key to body, and gives the result of
    // body, or none for no lease (with_region of a holder or of an entry of
    // the region cache).
    template <class Body>
        requires RegionReadBody<Body>
    [[nodiscard]] RegionReadAnswer<Body> with_lease_(::fixy::Option<LeaseKey> key, Body&& body) const noexcept {
        return region_of_(key).match(
            [&body](DagRef<RegionNode const> region) noexcept {
                return answer_region_read(*region, static_cast<Body&&>(body));
            },
            [] noexcept { return RegionReadAnswer<Body>{}; });
    }

    // Gives the holder the lease of key, and then ends its old lease.
    [[gnu::cold]] void replace_(Holder& holder, ::fixy::Option<LeaseKey> key) noexcept;

    // Writes the store word of each lease into the cells, in the order of the
    // slots of the table.  Complexity: O(CAP).
    [[gnu::cold]] void write_cells_() noexcept;

    ::fixy::SlotMap<Lease, LeaseSlots, LeaseMember, uint32_t, ::fixy::WithHolder> leases_;
    ::fixy::concurrent::AtomicSnapshot<CellWords, CellsWriter> cells_{};
};

}  // namespace crucible
