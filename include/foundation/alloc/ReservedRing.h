#pragma once

// A ring of records over one reservation of address space, whose pages a
// background thread makes resident ahead of the writer.
//
//   mint_reserved_ring<T, Owner, Least>(alloc, capacity, segment)
//                          the ring of capacity records in segments of segment
//                          records, or the error of the kernel.  The two
//                          counts are powers of two, segment is at most
//                          capacity, and capacity is at least Least
//   RingRun<T, Most>       a run of at most Most records, for a write
//   RingRun::of(view)      the run of a View of a fixed extent, with no check
//   RingRun::prefix_of(view, count)
//                          the run of the first count records of such a View
//   RingRun::check(view)   the run of a View, or none past Most records
//   run.count()            the count of the records as a Ranged<1, Most>, or
//                          none for a run of no record
//   ring.capacity()        the count of slots of the ring
//   ring.segment_count()   the count of segments of the ring
//   ring.populate_segment(segment)
//                          makes the pages of one segment resident, or gives
//                          the Errno of the kernel
//
// The doors of the Owner, the one class that befriends the ring:
//   ring.try_put_run(head, released, run, refresh)
//                          copy-constructs each record of run into the slots
//                          from the slot of head, and wraps at the end of the
//                          slots.  False when the ring has no room for the run
//                          (the room).  When released shows no room, refresh
//                          gives a later position
//   ring.put_run(position, run)
//                          the write alone, for an Owner that proves the room
//                          with counters of its own
//   ring.put_run_inside(slot, run)
//                          the same into the slots from slot on, for an Owner
//                          that also proves that the run ends inside the slots
//   ring.window_parts(position, count)
//                          the count records from the slot of position, as the
//                          View before the end of the slots and the View after
//                          it
//   ring.at(position)      the record in the slot of position
//   ring.prefetch_slot<Access>(position)
//                          asks the cache for each line of the slot
//   ring.fill_segment_part(segment, part, parts, stored)
//                          makes the pages of a part of a segment resident, the
//                          first ones with stores, which ends its records
//   ring.evict_segment(segment, evictor)
//                          writes the lines of a segment out of the caches, for
//                          a next writer that shares no L3 cache with the caller
//   ring.decommit_segment(segment)
//                          gives the frames of the whole pages of a segment
//                          back to the kernel, which ends its records
//   ring.bind_range(placement)
//                          the memory nodes of the pages that get a frame later
//   ring.holds(record)     true when the record lies in a slot of the ring
//   ring.storage()         the bytes of the ring, for the page doors
//
// Memory
//   The mint reserves capacity * sizeof(T) bytes of address space and commits
//   them for reads and writes.  No page has a frame then, so a ring of the
//   largest budget costs no memory until a writer reaches its pages.  The
//   pages of a segment fault in at their first touch, or ahead of it through
//   populate_segment, which issues MADV_POPULATE_WRITE (populate_by_kernel of
//   foundation/os/PageSource.h).  The kernel writes no byte of the process,
//   so a writer can fill the same segment at the same time.  A kernel below
//   5.14 gives deferred, and the writer then takes the faults.  Each other
//   refusal of the kernel gives its Errno to the caller.  The ring
//   decommits a page only through decommit_segment, a door of the Owner,
//   which proves that no writer and no reader is in the segment.  The
//   destructor unmaps the whole range.
//
//   The mint gives the range a placement before a page has a frame: the one of
//   its caller, or first_touch.  So no access of a record takes a fault of the
//   NUMA balancing of the kernel (the balancing of foundation/os/PageSource.h).
//   The kernel then moves no page of the ring to a writer that went to another
//   node.  An Owner that knows of the move binds the range again (bind_range),
//   and the pages that get a frame later follow the writer.
//
// Lock of the address space
//   A populate holds the lock of the whole address space for a read until its
//   last page.  A thread that maps or unmaps any memory needs that lock alone.
//   When a thread populates call after call, its next call takes the lock again
//   before the waiting thread is awake.  The kernel then gives the lock to the
//   waiting thread only after about 4 ms.
//
//   So an Owner that fills segment after segment calls fill_segment_part.  It
//   makes the first pages of a part with a store into each one, and a fault of a
//   store takes only the lock of the map of the ring (Linux 6.4 and later).  In
//   the time of these stores, the waiting thread wakes and takes the lock.  The
//   stores make pages that the part needs, so the gap costs only the faults.
//   A huge page takes 80 us in one fault, so a store takes it too.
//   Before Linux 6.4, each of these faults takes the lock of the address space
//   too, but for one page.  A store writes a byte, so the Owner must hold the
//   segment alone, and populate_segment needs no such proof.
//
// Huge pages
//   A ring whose mint gets HugeSegments can take huge pages for them.  The slots
//   then start at an offset, so the segments before them end at the border of a
//   unit of 2 MiB.  The mint gives the advice MADV_HUGEPAGE to the units one
//   time, before a page has a frame.  A later change of the advice would change
//   the map of the process, and a fault of a writer waits for such a change.
//
//   On a host whose setting names the advice, a fault with it compacts memory and
//   waits, up to some hundred milliseconds with fragmented memory (ThpDefrag of
//   fixy/os/ThpMode.h).  An Owner whose thread must not wait gives HugeSegments
//   only on a host of the other settings.  On each host, the Owner writes no
//   advised segment whose pages lack, so only the thread that makes the pages of
//   a segment takes such a fault.  A unit with a page already, a host
//   with no free huge page and a host whose small page is not 4 KiB keep small
//   pages (has_huge_page).  A huge page of 2 MiB costs one fault, and the small
//   pages of a unit cost 512.
//
//   A decommit of a segment inside a huge page splits its map into a table of
//   small pages.  No fault gives that unit a huge page again, until one call gives
//   the whole unit back.  So the Owner gives back units (unit_of, decommit_unit)
//   where it can.
//
//   The advice also holds for khugepaged, a thread of the kernel.  Some seconds
//   later it can join the small pages of an advised unit into a huge page, and it
//   then gives frames to the pages of the unit that have none.  So a unit with one
//   segment in use can hold 2 MiB again after its other segments went back.  A ring
//   holds at most 2 MiB for each unit with a segment that the Owner keeps.
//
// Room
//   Two doors of the Owner write a slot.  put_run tests nothing: the Owner proves
//   that the slots of the run hold no record that it keeps, such as a buffer that
//   gives each run of positions a segment of its own.  try_put_run tests the room
//   and writes in one call: head less released is the count of the records that
//   the writer keeps, and the ring has room for a run when the two counts together
//   are at most the capacity.  The test is a fact of the run, so it stays, and
//   the write tests no count again:
//     - The run fits the slots by its type.  A run has at most Most records,
//       and each ring of the type has at least Least slots, which its mint
//       checks one time.  A run whose Most is past Least does not compile.  So
//       no value of head or released, also a wrong one, gives a write past the
//       slots.
//     - The slots are free, because no answer of the test leaves the call.  So
//       no writer keeps an answer past a later write or a decommit, uses it two
//       times, or gives it to another ring.  Only the refresh of the Owner runs
//       between the test and the write.  It reads the released count, and it must
//       not write the ring: the write of the call would replace that record.
//   A View of window_parts and a reference of at() can be older than a write.
//   No rule ends them there: the protocol of the Owner keeps their records.
//
// Lifetime
//   No slot holds a record until a write copy-constructs one, so no record
//   starts over bytes.  A record of the ring is trivially destructible, so a
//   later write into the slot ends the old record and starts a new one.
//   window_parts, at and holds read only the slots that the protocol of the
//   Owner proves written, such as the published records of a metadata log.  So
//   the reads are doors of the Owner alone, and no other code reads a slot.

#include <foundation/Linear.h>
#include <foundation/NoObject.h>
#include <foundation/Platform.h>
#include <foundation/Transfer.h>
#include <foundation/contracts/Pre.h>
#include <foundation/core/AllocTag.h>
#include <foundation/core/Choice.h>
#include <foundation/core/Compare.h>
#include <foundation/core/Index.h>
#include <foundation/core/PowerOfTwo.h>
#include <foundation/core/Quantity.h>
#include <foundation/core/Record.h>
#include <foundation/core/Ref.h>
#include <foundation/core/Region.h>
#include <foundation/os/CacheLines.h>
#include <foundation/os/Errno.h>
#include <foundation/os/PageSource.h>

#include <cstddef>
#include <cstdint>
#include <new>
#include <type_traits>

namespace foundation::alloc {

// A record of a ring: a mutable object that the ring copies into a slot and
// ends with no destructor, at most at the alignment of a page.
template <class T>
concept ReservedRingElement = core::ViewElement<T> && (!std::is_const_v<T>) && std::is_trivially_destructible_v<T>
                           && std::is_nothrow_copy_constructible_v<T> && (alignof(T) <= 4096);

// Least is the least capacity of each ring of the type.
template <ReservedRingElement T, class Owner, std::uint64_t Least = 1>
    requires(Least >= 1)
class ReservedRing;

// A run of at most Most records for a write into a ring (the room).  Each door
// proves the bound once: of and prefix_of by the extent of the View, and check
// by one compare.  The constructor is private, and the seal of the View keeps
// std::bit_cast from a run of bytes.
template <class T, std::uint64_t Most>
    requires ReservedRingElement<T> && (Most >= 1)
class[[= ::foundation::transfer::refers{^^T}]] RingRun final {
    core::View<T const> records_{};

    constexpr explicit RingRun(core::View<T const> records) noexcept : records_{records} {}

public:
    // The most records of a run of the type.
    static constexpr std::uint64_t kMostRecords = Most;

    // The run of each record of a View of a fixed extent, with no check.
    template <std::size_t Extent>
        requires(Extent != core::dynamic_extent && Extent <= Most)
    [[nodiscard]] static constexpr RingRun of(core::View<T const, Extent> records) noexcept {
        return RingRun{core::View<T const>{records}};
    }

    // The run of the first count records of a View of a fixed extent, or of
    // each one when count is larger, with no check.
    template <std::size_t Extent>
        requires(Extent != core::dynamic_extent && Extent <= Most)
    [[nodiscard]] static constexpr RingRun prefix_of(core::View<T const, Extent> records, std::size_t count) noexcept {
        return RingRun{records.prefix_up_to(count)};
    }

    // The run of each record of a View, or none for more than Most records: an
    // Option<RingRun>, whose body comes after the class.  Complexity: one
    // compare.
    [[nodiscard]] static constexpr auto check(core::View<T const> records) noexcept;

    [[nodiscard]] constexpr core::View<T const> view() const noexcept { return records_; }

    // The count of the records, or no value for a run of no record: an
    // Option<core::Ranged<1, Most>>.  A caller that must handle an empty run
    // gets the bound of the run with its test of zero.  Each door above proves
    // the bound Most, and the assume states it, so the check of the range folds
    // away after the test of zero.  Complexity: one compare.
    [[nodiscard]] constexpr auto count() const noexcept {
        using Count = core::Ranged<1, static_cast<std::int64_t>(Most)>;
        std::size_t const records = records_.size();
        [[assume(records <= Most)]];
        if (records == 0) [[unlikely]] {
            return core::Option<Count>{core::none};
        }
        return Count::check(records);
    }
};

template <class T, std::uint64_t Most>
    requires ReservedRingElement<T> && (Most >= 1)
constexpr auto RingRun<T, Most>::check(core::View<T const> records) noexcept {
    using Checked = core::Option<RingRun>;
    if (records.size() > Most) [[unlikely]] {
        return Checked{core::none};
    }
    return Checked::some(RingRun{records});
}

// The domain of a count of the records of a ring: its capacity and its
// segment.
struct RingRecordsTag final {};

// A count of the records of a ring, a power of two, so the slot of a position
// is one AND and the segment count is one shift.
using RingRecords = core::PowerOfTwo<RingRecordsTag, std::uint64_t>;

// A count of the segments of a ring.
struct RingSegmentDomain final {};
using RingSegments = core::CountOf<RingSegmentDomain, std::uint64_t>;

// The segments of a ring that can take huge pages, from first up to end (the
// huge pages).
struct HugeSegments {
    RingSegments first{0};
    RingSegments end{0};
};

// A unit of 2 MiB of the huge pages: its offset in the range of its ring, and
// the segments from first up to end that have a byte in it.
struct HugeUnit {
    core::ByteCount start{0};
    std::uint64_t first = 0;
    std::uint64_t end = 0;
};

// The place of the slots of a ring in its reservation (the huge pages), which
// mint_reserved_ring chooses.
struct RingPlace {
    // The page of a host whose huge page has kHugePageBytes.
    static constexpr std::size_t kSmallPage = 4096;

    // The bytes before the first slot, and the offsets of the units that can
    // take huge pages, from huge_from up to huge_end.
    core::ByteCount lead{0};
    core::ByteCount huge_from{0};
    core::ByteCount huge_end{0};

    // The place of a ring whose bytes from first up to end can take huge
    // pages.  The bytes before first end at the border of a unit, or less than
    // one page before it.
    [[nodiscard]] static constexpr RingPlace of(core::ByteCount first, core::ByteCount end) noexcept {
        std::size_t const unit = core::kHugePageBytes.raw();
        std::size_t const lead = (unit - first.raw() % unit) % unit / kSmallPage * kSmallPage;
        return RingPlace{.lead = core::ByteCount{lead},
                         .huge_from = core::ByteCount{(lead + first.raw() + unit - 1) / unit * unit},
                         .huge_end = core::ByteCount{(lead + end.raw()) / unit * unit}};
    }
};

namespace detail {

// The one builder of a ring from a reservation, which mint_reserved_ring
// calls.  The ring befriends it, so only the mint builds a ring.
struct ReservedRingBuild;

// The bytes of a ring from the offset from up to end, for the doors of its reservation.
[[nodiscard]] inline os::ReservedRange ring_part_(os::Reservation const& reservation, core::ByteCount from,
                                                  core::ByteCount end) noexcept {
    return reservation.range(core::side_as<os::side::RangeStart>(from), core::ByteCount{end.raw() - from.raw()})
        .expect("a part of a ring lies inside its reservation");
}

// Gives the range of a ring a placement, and each part of it the policy of the pages that it takes (the
// policy of one node of foundation/os/PageSource.h): huge pages from huge_from up to huge_end, and base
// pages elsewhere.  The result is the one of the bind.
[[nodiscard]] inline os::Placement place_ring_(os::Reservation& reservation, core::ByteCount huge_from,
                                               core::ByteCount huge_end, os::Placement placement) noexcept {
    os::Placement const bound = reservation.bind(reservation.whole(), placement);
    if (huge_from < huge_end) {
        static_cast<void>(reservation.advise_huge(ring_part_(reservation, huge_from, huge_end), placement));
    }
    return bound;
}

// Keeps the parts of a ring that take base pages free of huge pages.  Some hosts give huge pages with no
// advice, and with the policy of base pages they can come from a far node.
inline void keep_base_pages_(os::Reservation& reservation, core::ByteCount huge_from,
                             core::ByteCount huge_end) noexcept {
    core::ByteCount const first{0};
    bool const has_units = huge_from < huge_end;
    core::ByteCount const end_of_first = has_units ? huge_from : reservation.size();
    if (first < end_of_first) {
        static_cast<void>(reservation.advise_no_huge(ring_part_(reservation, first, end_of_first)));
    }
    if (has_units && huge_end < reservation.size()) {
        static_cast<void>(reservation.advise_no_huge(ring_part_(reservation, huge_end, reservation.size())));
    }
}

// Copies Bytes bytes in pieces of 64, 32, 16, 8 and fewer bytes.  Each piece
// is a copy of a constant size, which GCC makes one move of a register.  A
// copy of the Bytes bytes at once can compile to a string move, whose start
// costs more than the copy of a record.
template <std::size_t Bytes>
[[gnu::always_inline]] inline void copy_in_pieces_(std::uint8_t* target, std::uint8_t const* source) noexcept {
    if constexpr (Bytes >= 64) {
        __builtin_memcpy(target, source, 64);
        copy_in_pieces_<Bytes - 64>(target + 64, source + 64);
    } else if constexpr (Bytes >= 32) {
        __builtin_memcpy(target, source, 32);
        copy_in_pieces_<Bytes - 32>(target + 32, source + 32);
    } else if constexpr (Bytes >= 16) {
        __builtin_memcpy(target, source, 16);
        copy_in_pieces_<Bytes - 16>(target + 16, source + 16);
    } else if constexpr (Bytes >= 8) {
        __builtin_memcpy(target, source, 8);
        copy_in_pieces_<Bytes - 8>(target + 8, source + 8);
    } else if constexpr (Bytes > 0) {
        __builtin_memcpy(target, source, Bytes);
    }
}

}  // namespace detail

}  // namespace foundation::alloc

namespace foundation::core {

// The door of a ring to the raw constructors of a View.  The invariant: the
// Owner of the ring proves that each slot of the run holds a record that a
// write built and that no later write ended, and the run lies within one lap of
// the slots.  ReservedRing is the one friend, and its window_parts is a door
// of the Owner alone.
class ReservedRingDoor final : ::foundation::NoObject<ReservedRingDoor> {
    template <::foundation::alloc::ReservedRingElement T, class Owner, std::uint64_t Least>
        requires(Least >= 1)
    friend class ::foundation::alloc::ReservedRing;

    // The count records from first.
    template <class T>
    [[nodiscard]] static View<T const> written_run_(T const* first, std::size_t count) noexcept {
        return View<T const>{first, count};
    }
};

}  // namespace foundation::core

namespace foundation::alloc {

// The ring states by_arguments<0>{} of foundation/Transfer.h: it owns its
// records and the range of its slots, as a FixedHeapArray owns its elements,
// and it moves between threads as its record type does.  Its one pointer
// names the first byte of its own reservation.
template <ReservedRingElement T, class Owner, std::uint64_t Least>
    requires(Least >= 1)
class[[= ::foundation::transfer::by_arguments<0>{}]] ReservedRing final {
public:
    // The least capacity of a ring of the type.
    static constexpr std::uint64_t kLeastRecords = Least;

    ReservedRing(ReservedRing const&) = delete("a ring owns its reservation, and a copy would unmap it two times");
    ReservedRing& operator=(ReservedRing const&) = delete("a ring owns its reservation");
    ReservedRing(ReservedRing&&) noexcept = default;
    ReservedRing& operator=(ReservedRing&&) noexcept = delete("a ring keeps the one reservation of its mint");
    ~ReservedRing() = default;

    [[nodiscard]] std::uint64_t capacity() const noexcept { return capacity_.value(); }
    [[nodiscard]] std::uint64_t segment_records() const noexcept { return segment_.value(); }
    [[nodiscard]] std::uint64_t segment_count() const noexcept { return segment_.quotient(capacity_.value()); }

    // Makes the pages of the segment resident for a write with
    // MADV_POPULATE_WRITE, and changes no byte.  A writer can write the
    // segment at the same time.  The result is the answer of
    // populate_by_kernel of foundation/os/PageSource.h: kernel, deferred for
    // a kernel below 5.14, or the Errno of each other refusal.  The segment is
    // below segment_count(), and its pages lie inside the committed range of
    // the ring, so a part that the range does not hold ends the process.
    // Complexity: one call of the kernel, and a fault for each page with no
    // frame.
    [[nodiscard]] core::Result<os::PopulateKind, os::Errno> populate_segment(std::uint64_t segment) noexcept {
        return populate_segment_part(segment, 0, 1);
    }

    // Makes one of parts parts of the segment resident, as populate_segment
    // does for the whole segment.  The parts split the bytes of the segment
    // at whole pages, and the parts 0 to parts - 1 together cover each page of
    // the segment.  A caller that reads a stop between two parts waits for at
    // most one part.  Complexity: one call of the kernel, and a fault for
    // each page of the part with no frame.
    [[nodiscard]] core::Result<os::PopulateKind, os::Errno>
    populate_segment_part(std::uint64_t segment, std::uint64_t part, std::uint64_t parts) noexcept {
        return populate_pages_(pages_of_part_(segment, part, parts));
    }

    // True when some segments of the ring can take huge pages (the huge pages).
    [[nodiscard]] bool takes_huge_pages() const noexcept { return huge_from_ < huge_end_; }

    // Tells whether the unit of 2 MiB that holds the end of the segment has a huge page, right after
    // the segment got its pages.  The last page of that unit lies in a later segment, and it has a
    // frame when the page is a huge one.  Only the first segment of a unit tells: with the pages of
    // an earlier one, the unit takes small pages on each host.  So there is no value for another
    // segment, for a unit that ends with the segment, and for one that takes no huge page.  A host
    // that refuses the question, such as one with a filter of its calls, gives no value either.  When
    // a later segment of the unit had its pages before, the answer is true.  The segment is below
    // segment_count().  Complexity: one call of the kernel.
    [[nodiscard]] core::Option<bool> has_huge_page(std::uint64_t segment) noexcept {
        CRUCIBLE_PRE(segment < segment_count());
        std::size_t const unit = core::kHugePageBytes.raw();
        std::size_t const end = offset_of_(segment + 1);
        std::size_t const unit_end = (end + unit - 1) / unit * unit;
        if (unit_end == end || unit_end <= huge_from_.raw() || unit_end > huge_end_.raw()) return core::none;
        if (unit_end - unit < offset_of_(segment)) return core::none;
        core::ByteCount const page = reservation_.page_size();
        // The kernel gives enoent for a page with no frame.
        return reservation_.node_of_first_page(part_(unit_end - page.raw(), page))
            .match([](os::NumaNodeId) noexcept { return core::some(true); },
                   [](os::Errno refusal) noexcept {
                       return refusal == os::Errno::enoent ? core::some(false) : core::Option<bool>{core::none};
                   });
    }

    // The unit of the huge pages that holds the end of the segment, or none for a segment whose end
    // lies outside them.  O(1).
    [[nodiscard]] core::Option<HugeUnit> unit_of(std::uint64_t segment) const noexcept {
        std::size_t const unit = core::kHugePageBytes.raw();
        std::size_t const segment_bytes = segment_.value() * sizeof(T);
        std::size_t const start = (offset_of_(segment + 1) - 1) / unit * unit;
        if (start < huge_from_.raw() || start + unit > huge_end_.raw()) return core::none;
        return core::some(HugeUnit{.start = core::ByteCount{start},
                                   .first = (start - lead_.raw()) / segment_bytes,
                                   .end = (start + unit - lead_.raw() + segment_bytes - 1) / segment_bytes});
    }

private:
    // The offset of the first byte of a segment in the committed range.
    [[nodiscard]] std::size_t offset_of_(std::uint64_t segment) const noexcept {
        return lead_.raw() + segment * segment_.value() * sizeof(T);
    }

    // The part of bytes at the offset at of the committed range.
    [[nodiscard]] os::CommittedRange part_(std::size_t at, core::ByteCount bytes) const noexcept {
        return reservation_.part_of(committed_, core::side_as<os::side::RangeStart>(core::ByteCount{at}), bytes)
            .expect("the part lies inside the committed range of its ring");
    }

    // The offsets of the first byte of the whole pages of one part of a segment, and of the byte after them.
    struct PartPages {
        std::size_t first = 0;
        std::size_t end = 0;
    };
    [[nodiscard]] PartPages pages_of_part_(std::uint64_t segment, std::uint64_t part,
                                           std::uint64_t parts) const noexcept {
        CRUCIBLE_PRE(segment < segment_count());
        CRUCIBLE_PRE(parts > 0 && part < parts);
        std::size_t const page = reservation_.page_size().raw();
        std::size_t const segment_bytes = segment_.value() * sizeof(T);
        std::size_t const first = offset_of_(segment) + part * segment_bytes / parts;
        std::size_t const end = offset_of_(segment) + (part + 1) * segment_bytes / parts;
        return PartPages{.first = first / page * page, .end = (end + page - 1) / page * page};
    }
    [[nodiscard]] core::Result<os::PopulateKind, os::Errno> populate_pages_(PartPages pages) noexcept {
        return reservation_.populate_by_kernel(part_(pages.first, core::ByteCount{pages.end - pages.first}));
    }
    // Stores a zero into the byte at the offset of the committed range.
    void store_zero_(std::size_t offset) noexcept {
        __atomic_store_n(&*storage().get(offset).expect("the byte lies inside the committed range of its ring"),
                         std::uint8_t{0}, __ATOMIC_RELAXED);
    }

    friend Owner;
    friend struct detail::ReservedRingBuild;

    ReservedRing(os::Reservation&& reservation, os::CommittedRange committed, RingRecords capacity, RingRecords segment,
                 RingPlace place) noexcept
        : reservation_{static_cast<os::Reservation&&>(reservation)},
          committed_{committed},
          capacity_{capacity},
          segment_{segment},
          lead_{place.lead},
          huge_from_{place.huge_from},
          huge_end_{place.huge_end} {
        // first_of_ is a hidden friend of View, which the lookup of its
        // arguments finds.
        first_ = first_of_(core::detail::BaseLayerRead{}, reservation_.bytes_of(committed_)) + lead_.raw();
    }

    // The address of the slot of position.
    [[nodiscard]] CRUCIBLE_INLINE std::uint8_t* slot_bytes_(std::uint64_t position) const noexcept {
        return first_ + capacity_.remainder(position) * sizeof(T);
    }

    // Copy-constructs each record of part into the slots from slot on.  The
    // part ends at or before the end of the slots.
    // A record that a memcpy copies starts its life in the copy (an implicit
    // lifetime type).  Each such record goes in pieces of a constant size
    // (copy_in_pieces_), which are register moves.  A copy of the record as
    // an object, or of its bytes at once, compiles to a string move in the
    // hot record path, and a copy of the whole part to a call of the library
    // or a string move.  The start of each costs more than the copy of a
    // short run.  Each other record is copy-constructed in its slot.
    CRUCIBLE_INLINE void construct_(std::uint64_t slot, core::View<T const> part) noexcept {
        std::uint8_t* at = first_ + slot * sizeof(T);
        for (T const& record : part) {
            if constexpr (core::CopyElement<T>) {
                detail::copy_in_pieces_<sizeof(T)>(at,
                                                   static_cast<std::uint8_t const*>(static_cast<void const*>(&record)));
            } else {
                ::new(static_cast<void*>(at)) T(record);
            }
            at += sizeof(T);
        }
    }

    // Writes the run at the position head, or gives false when the ring has no
    // room for it (the room).  released is the position of the oldest record
    // that the writer keeps, as the writer last read it: an older value only
    // refuses more.  When it refuses, the door calls refresh one time for the
    // position of that time, and tests again.
    //
    // The Owner proves that released is at most head, so head - released is the
    // count of the kept records.  The test decides which records the write
    // replaces.  It is not what keeps the write in the slots: that is the bound
    // Most of the run.  The refresh runs between the test and the write, so the
    // door reads the View of the run one time, before the test, and the write
    // takes the records that the test counted.  Complexity: O(1) for each
    // record, and one compare, or two and the refresh.
    template <std::uint64_t Most, class Refresh>
        requires(Most <= Least) && ::foundation::linear::LentNothrowCallTo<std::uint64_t, Refresh const&>
    [[nodiscard]] CRUCIBLE_INLINE bool try_put_run(std::uint64_t head, std::uint64_t released,
                                                   RingRun<T, Most> const& run, Refresh const& refresh) noexcept {
        core::View<T const> const records = run.view();
        std::uint64_t const end = head + records.size();
        if (end - released > capacity_.value()) [[unlikely]] {
            if (end - ::foundation::linear::call_lent(refresh) > capacity_.value()) [[unlikely]] {
                return false;
            }
        }
        copy_run_(head, records);
        return true;
    }

    // Writes the run into the slots from the slot of position on, with no test, for
    // an Owner that proved with its own counters that these slots hold no kept
    // record.  The bound Most of the run keeps the write in the slots, as for
    // try_put_run.  Complexity: O(1) for each record.
    template <std::uint64_t Most>
        requires(Most <= Least)
    CRUCIBLE_INLINE void put_run(std::uint64_t position, RingRun<T, Most> const& run) noexcept {
        copy_run_(position, run.view());
    }

    // Writes the run into the slots from slot on, for an Owner that proved two facts: these slots
    // hold no kept record, and the run ends at or before the end of the slots.  An Owner whose runs
    // lie in segments has the second fact from the segment.  So the door computes no slot from a
    // position and tests for no wrap.  Complexity: O(1) for each record.
    template <std::uint64_t Most>
        requires(Most <= Least)
    CRUCIBLE_INLINE void put_run_inside(std::uint64_t slot, RingRun<T, Most> const& run) noexcept {
        copy_inside_(slot, run.view());
    }

    // The copy of put_run_inside, a function of its own for the reason of copy_run_.
    [[gnu::noinline, gnu::hot]] void copy_inside_(std::uint64_t slot, core::View<T const> run) noexcept {
        construct_(slot, run);
    }

    // Copy-constructs each record of run into the slots from the slot of
    // position on, and wraps at the end of the slots.  Only try_put_run and put_run
    // call it, so the run holds at most Least records.  Complexity: O(run.size()).
    //
    // The copy is a function of its own.  Its loop holds more registers than
    // the code around a call of it, and a function that inlines the loop saves
    // those registers and aligns the stack at its entry, on each path.  A
    // caller with a path that does not copy, such as the replay of an op in
    // Vigil::dispatch_op, then pays the frame of the copy on that path too
    // (test/shape/check_frames.py).  The copy makes no call, so it is a leaf
    // with no frame, and its call costs the record path about as much as the
    // call of memcpy that it replaces.
    [[gnu::noinline, gnu::hot]] void copy_run_(std::uint64_t position, core::View<T const> run) noexcept {
        std::uint64_t const count = run.size();
        std::uint64_t const slot = capacity_.remainder(position);
        std::uint64_t const room = capacity_.value() - slot;
        std::uint64_t const head = count <= room ? count : room;
        construct_(slot, run.window(0, head).expect("the first part lies in the run"));
        if (head < count) [[unlikely]] {
            construct_(0, run.window(head, count - head).expect("the second part lies in the run"));
        }
    }

    // The count records from the slot of position, as two Views: the records
    // before the end of the slots, and the records from the first slot on.  The
    // Owner proves each record written.  The count comes from two counters of
    // two threads, and no type ties it to this ring, so its one test against the
    // capacity stays here, for the two Views.  Complexity: O(1).
    [[nodiscard]] core::Record<core::View<T const>, core::View<T const>>
    window_parts(std::uint64_t position, std::uint64_t count) const noexcept {
        CRUCIBLE_PRE(count <= capacity_.value());
        std::uint64_t const room = capacity_.value() - capacity_.remainder(position);
        std::uint64_t const head = count <= room ? count : room;
        return {core::ReservedRingDoor::written_run_(__builtin_addressof(at(position)), head),
                core::ReservedRingDoor::written_run_(__builtin_addressof(at(0)), count - head)};
    }

    // Asks the cache for each line of the slot of position, at each 64 bytes
    // from its first byte, such as for the slot of the next write.  The hint
    // reads no byte, so the slot needs no record.
    template <core::PrefetchAccess Access>
        requires(Access == core::PrefetchAccess::read || Access == core::PrefetchAccess::write)
    CRUCIBLE_INLINE void prefetch_slot(std::uint64_t position) const noexcept {
        std::uint8_t const* const slot = slot_bytes_(position);
        for (std::size_t offset = 0; offset < sizeof(T); offset += 64)
            core::detail::prefetch_line_<Access, 3>(slot + offset);
    }

    // Makes one of parts parts of the segment resident: the first stored pages with a store of one zero byte
    // into each, inside the bytes of the segment, and the others as populate_segment_part does (the lock of
    // the address space).  Before that call, one more store takes each huge page that begins in the part.
    // Each record of the part ends, and no record of another segment changes.  The Owner proves that no other
    // thread reads or writes the segment during the call.  The result is touched for a part with no more
    // pages than stored, and the answer of populate_segment_part for each other part.  Complexity: at most
    // one fault for each of these stores, and one call of the kernel.
    [[nodiscard]] core::Result<os::PopulateKind, os::Errno>
    fill_segment_part(std::uint64_t segment, std::uint64_t part, std::uint64_t parts, std::uint64_t stored) noexcept {
        PartPages const pages = pages_of_part_(segment, part, parts);
        std::size_t const page = reservation_.page_size().raw();
        std::size_t const called_from = core::min(pages.end, pages.first + stored * page);
        // The first page of a segment can hold the last records of the segment before it.
        for (std::size_t offset = pages.first; offset < called_from; offset += page)
            store_zero_(core::max(offset, offset_of_(segment)));
        if (called_from == pages.end) return os::PopulateKind::touched;
        std::size_t const unit = core::kHugePageBytes.raw();
        for (std::size_t offset = (called_from + unit - 1) / unit * unit; offset < pages.end; offset += unit)
            if (huge_from_.raw() <= offset && offset < huge_end_.raw()) store_zero_(offset);
        return populate_pages_(PartPages{.first = called_from, .end = pages.end});
    }

    // Writes the lines of the segment to the memory and takes them out of each cache
    // (foundation/os/CacheLines.h).  The call changes no record, so it can run beside a reader and
    // beside a writer.  The segment is below segment_count(), and each page of it has a frame: a line
    // without one costs a fault.  Complexity: one instruction for each line.
    void evict_segment(std::uint64_t segment, os::LineEvictor const& evictor) noexcept {
        CRUCIBLE_PRE(segment < segment_count());
        evictor.evict(storage()
                          .window(offset_of_(segment), segment_.value() * sizeof(T))
                          .expect("a segment lies inside the committed range of its ring"));
    }

    // Gives the frames of the whole pages of the segment back to the kernel
    // with MADV_DONTNEED, and gives the bytes that went back, or the refusal
    // of the kernel, after which the segment keeps its frames and its bytes.
    // Each record of the pages that went back ends, and a slot there reads
    // zero bytes until a later write.  A page that the segment shares with
    // the next or the previous segment keeps its frame, so no record of
    // another segment changes.  The Owner proves that no reader holds a
    // record of the segment and that no writer writes it during the call.
    // The segment is below segment_count().  Complexity: one call of the
    // kernel, two for a range that a lock holds.
    [[nodiscard]] core::Result<std::uint64_t, os::DecommitRefusal> decommit_segment(std::uint64_t segment) noexcept {
        CRUCIBLE_PRE(segment < segment_count());
        std::size_t const page = reservation_.page_size().raw();
        std::size_t const segment_bytes = segment_.value() * sizeof(T);
        std::size_t const first = lead_.raw() + (segment * segment_bytes + page - 1) / page * page;
        std::size_t const end = lead_.raw() + ((segment + 1) * segment_bytes) / page * page;
        if (end <= first) return std::uint64_t{0};
        os::CommittedRange const pages =
            reservation_
                .part_of(committed_, core::side_as<os::side::RangeStart>(core::ByteCount{first}),
                         core::ByteCount{end - first})
                .expect("the whole pages of a segment lie inside the committed range of its ring");
        CRUCIBLE_TRY(released, reservation_.decommit(pages, os::PurgeKind::dont_need));
        static_cast<void>(released);
        return std::uint64_t{pages.size().raw()};
    }

    // Gives the frames of a whole unit back in one call, so the unit can take a huge page again (the
    // huge pages).  Each record with a byte in the unit ends.  The Owner proves that no reader and no
    // writer is in a segment of the unit during the call.  The unit comes from unit_of.  Complexity:
    // one call of the kernel, two for a range that a lock holds.
    [[nodiscard]] core::Result<core::Unit, os::DecommitRefusal> decommit_unit(HugeUnit const& unit) noexcept {
        CRUCIBLE_PRE(huge_from_ <= unit.start && unit.start < huge_end_);
        CRUCIBLE_TRY(released,
                     reservation_.decommit(part_(unit.start.raw(), core::kHugePageBytes), os::PurgeKind::dont_need));
        static_cast<void>(released);
        return core::Unit{};
    }

    // Gives the whole range a placement again, for each page that gets a frame later.  A page with a
    // frame stays where it is.  The call changes no byte, so it can run beside a reader and beside a
    // writer.  It takes the lock of the address space for some microseconds, and a page fault of the
    // process waits for it in that time.  The result is the placement of Reservation::bind, which is
    // unknown after a refusal.  Complexity: one call of the kernel, two more for a ring with huge
    // pages, and one more on a kernel below 5.15.
    [[nodiscard]] os::Placement bind_range(os::Placement placement) noexcept {
        return detail::place_ring_(reservation_, huge_from_, huge_end_, placement);
    }

    // The record in the slot of position, which the Owner proves written.
    [[nodiscard]] T const& at(std::uint64_t position) const noexcept {
        return *__builtin_launder(static_cast<T const*>(static_cast<void const*>(slot_bytes_(position))));
    }

    // True when the record lies in a slot of the ring.  The test compares
    // addresses only, and reads no slot.
    [[nodiscard]] bool holds(T const& record) const noexcept {
        std::uintptr_t const address = __builtin_bit_cast(std::uintptr_t, __builtin_addressof(record));
        std::uintptr_t const first = __builtin_bit_cast(std::uintptr_t, first_);
        return address >= first && address - first < capacity_.value() * sizeof(T);
    }

    // The bytes of the ring, which the page doors read as a range only.
    [[nodiscard]] core::View<std::uint8_t> storage() & noexcept { return reservation_.bytes_of(committed_); }

    os::Reservation reservation_;
    os::CommittedRange committed_;
    std::uint8_t* first_ = nullptr;
    RingRecords capacity_{std::uint64_t{1}};
    RingRecords segment_{std::uint64_t{1}};
    // The bytes of the range before the first slot, a whole count of pages, and the offsets of the
    // units that can hold huge pages.
    core::ByteCount lead_{0};
    core::ByteCount huge_from_{0};
    core::ByteCount huge_end_{0};
};

namespace detail {

struct ReservedRingBuild {
    template <ReservedRingElement T, class Owner, std::uint64_t Least>
    [[nodiscard]] static ReservedRing<T, Owner, Least> build(os::Reservation&& reservation,
                                                             os::CommittedRange committed, RingRecords capacity,
                                                             RingRecords segment, RingPlace place) noexcept {
        return ReservedRing<T, Owner, Least>{static_cast<os::Reservation&&>(reservation), committed, capacity, segment,
                                             place};
    }
};

}  // namespace detail

// The most bytes of the range of a ring of so many records: the records, less than one huge page
// before them (the huge pages), and the rest of the last page.  Each page of the range can have a
// frame, also one of a segment that holds no record, because a huge page reaches into the segments
// beside its own.
template <ReservedRingElement T>
[[nodiscard]] constexpr core::ByteCount most_ring_bytes(core::ElementCount records) noexcept {
    std::size_t const around = core::strict_mul(core::kHugePageBytes.raw(), std::size_t{2});
    return core::ByteCount{core::strict_add(core::strict_mul(records.raw(), sizeof(T)), around)};
}

// Reserves and commits the address space of the ring.  Each count is a power
// of two by its type, segment is at most capacity, and capacity is at least
// Least, the bound that each write relies on (the room).  The mint takes the
// allocation capability (foundation/core/AllocTag.h), because the ring takes
// pages of memory.  The reserve and the commit give the error of the kernel.
// placement names the memory nodes of the pages.  A kernel that refuses it
// leaves the ring as it is.
//
// With HugeSegments, these segments get the advice for huge pages (the huge pages).  A kernel that
// refuses the advice gives small pages.  In a ring with the placement of a node, each other segment gets
// the advice for no huge page.  Complexity: three calls of the kernel, three more with HugeSegments, and
// two more with a node.
template <ReservedRingElement T, class Owner, std::uint64_t Least = 1>
    requires(Least >= 1)
[[nodiscard]] core::Result<ReservedRing<T, Owner, Least>, os::Errno>
mint_reserved_ring(core::Alloc /*allocation*/, RingRecords capacity, RingRecords segment,
                   core::Option<HugeSegments> huge = core::none,
                   os::Placement placement = os::Placement::first_touch()) noexcept {
    CRUCIBLE_FATAL_INVARIANT(capacity.value() >= Least);
    CRUCIBLE_PRE(segment <= capacity);
    CRUCIBLE_PRE(capacity.value() <= (std::uint64_t{1} << 40) / sizeof(T));
    RingPlace place{};
    os::ReserveAlignment alignment = os::ReserveAlignment::page;
    for (HugeSegments const segments : huge) {
        CRUCIBLE_PRE(segments.first <= segments.end && segments.end.raw() <= segment.quotient(capacity.value()));
        std::size_t const segment_bytes = segment.value() * sizeof(T);
        place = RingPlace::of(core::ByteCount{segments.first.raw() * segment_bytes},
                              core::ByteCount{segments.end.raw() * segment_bytes});
        alignment = os::ReserveAlignment::huge_page;
    }
    CRUCIBLE_TRY(reservation, os::reserve(core::ByteCount{place.lead.raw() + capacity.value() * sizeof(T)}, alignment));
    if (reservation.page_size().raw() != RingPlace::kSmallPage) place.huge_end = place.huge_from;
    static_cast<void>(detail::place_ring_(reservation, place.huge_from, place.huge_end, placement));
    if (placement.kind() == os::PlacementKind::node) {
        detail::keep_base_pages_(reservation, place.huge_from, place.huge_end);
    }
    CRUCIBLE_TRY(committed, reservation.commit(reservation.whole()));
    return detail::ReservedRingBuild::build<T, Owner, Least>(static_cast<os::Reservation&&>(reservation), committed,
                                                             capacity, segment, place);
}

}  // namespace foundation::alloc
