// The ring of foundation/alloc/ReservedRing.h.
//
// A run that fits writes its slots, and a run at the end of the slots wraps
// to the first slot.  A window reads the written records back, and a record
// of the ring lies in it.  The ring takes only the records that fit beside
// the kept ones, and it asks for a later released position only when the old
// one shows no room.  A record that is not trivially copyable is
// copy-constructed in its slot, and each other record goes in one copy of
// the run.  The segments split the slots, and a populate of
// each segment changes no record.  A populate that the kernel refuses gives
// its Errno.  A decommit of a segment zeroes only the
// whole pages inside it.  A fill of a part of a segment makes its pages
// alone and writes inside the segment alone.  Two threads: one writes laps of the ring
// while the other populates each segment at the same time, and each record
// reads back after its write, with no zero byte in it.  The tsan preset runs
// the test, so a populate that wrote a byte of a slot would race the writer.

#include <foundation/alloc/ReservedRing.h>

#include <fixy/Core.h>
#include <fixy/Ctx.h>
#include <fixy/check/Check.h>
#include <fixy/os/NumaPlacement.h>
#include <fixy/os/ThreadTasks.h>
#include <foundation/Quarantine.h>
#include <foundation/core/Immortal.h>
#include <foundation/effects/Effect.h>
#include <foundation/os/KernelFloor.h>
#include <foundation/os/PageSource.h>

#include <cstdint>
#include <utility>

namespace {

constexpr ::fixy::TestRunnerCtx kTest{::foundation::effects::testing::test()};
// The allocation capability of the mint of a ring.
constexpr ::foundation::core::Alloc kAlloc = ::foundation::effects::testing::test().alloc;

namespace alloc = ::foundation::alloc;
namespace os = ::foundation::os;

// A record of three words, none of them zero in a written record.
struct Record {
    std::uint64_t index = 0;
    std::uint64_t square = 0;
    std::uint64_t mark = 0;
};

[[nodiscard]] constexpr Record record_of(std::uint64_t index) noexcept {
    return Record{.index = index + 1, .square = (index + 1) * (index + 1), .mark = 0xa5a5a5a5a5a5a5a5};
}

[[nodiscard]] constexpr bool is_record_of(Record const& record, std::uint64_t index) noexcept {
    Record const expected = record_of(index);
    return record.index == expected.index && record.square == expected.square && record.mark == expected.mark;
}

constexpr std::uint64_t kCapacity = 1024;
constexpr std::uint64_t kSegment = 256;

// The owner of the rings of the test: the one class that reaches the doors of
// the Owner.
struct RingOwner {
    using Ring = alloc::ReservedRing<Record, RingOwner, kCapacity>;
    using Run = alloc::RingRun<Record, kCapacity>;

    // Writes the run at position over the records of the slots: the writer
    // keeps no record, so the ring has room for each run of its type.
    template <std::size_t Extent>
    static void put(Ring& ring, std::uint64_t position, ::fixy::View<Record const, Extent> run) noexcept {
        ring.put_run(position, Run::of(run));
    }
    // Writes the run into the slots from slot on, with the end of the run inside the slots.
    static void put_inside(Ring& ring, std::uint64_t slot, Run const& run) noexcept { ring.put_run_inside(slot, run); }
    // Writes the run at head beside the records from released on, or gives
    // false when the ring has no room.  later is the answer of the refresh,
    // and refreshes counts its calls.
    [[nodiscard]] static bool put_beside(Ring& ring, std::uint64_t head, std::uint64_t released, std::uint64_t later,
                                         Run run, std::uint64_t& refreshes) noexcept {
        return ring.try_put_run(head, released, run, [&refreshes, later] noexcept {
            ++refreshes;
            return later;
        });
    }
    // Writes the run at head with a refresh that gives the name of the run
    // the run longer in the middle of the call, and frees one slot.
    [[nodiscard]] static bool put_while_the_run_changes(Ring& ring, std::uint64_t head, Run run,
                                                        Run const& longer) noexcept {
        return ring.try_put_run(head, head - kCapacity, run, [&run, &longer, head] noexcept {
            run = longer;
            return head - kCapacity + 1;
        });
    }
    // The first record of the window of count records from position, and the
    // counts of its two parts.
    [[nodiscard]] static Record first_of_window(Ring const& ring, std::uint64_t position, std::uint64_t count,
                                                std::uint64_t& front_count, std::uint64_t& back_count) noexcept {
        auto const parts = ring.window_parts(position, count);
        front_count = parts.at(::fixy::index<0>()).size();
        back_count = parts.at(::fixy::index<1>()).size();
        return *parts.at(::fixy::index<0>()).get(0).expect("a window of the test holds a record");
    }
    // The first record of the part after the end of the slots.
    [[nodiscard]] static Record first_past_the_end(Ring const& ring, std::uint64_t position,
                                                   std::uint64_t count) noexcept {
        auto const parts = ring.window_parts(position, count);
        return *parts.at(::fixy::index<1>()).get(0).expect("the window passes the end of the slots");
    }
    [[nodiscard]] static Record at(Ring const& ring, std::uint64_t position) noexcept { return ring.at(position); }
    [[nodiscard]] static bool holds(Ring const& ring, Record const& record) noexcept { return ring.holds(record); }
    [[nodiscard]] static bool holds_slot(Ring const& ring, std::uint64_t position) noexcept {
        return ring.holds(ring.at(position));
    }
    // The bytes that the decommit gave back, or zero for a refusal of the kernel.
    [[nodiscard]] static std::uint64_t decommit(Ring& ring, std::uint64_t segment) noexcept {
        ::fixy::Result<std::uint64_t, os::DecommitRefusal> const released = ring.decommit_segment(segment);
        return released.match([](std::uint64_t bytes) noexcept { return bytes; },
                              [](os::DecommitRefusal /*refusal*/) noexcept { return std::uint64_t{0}; });
    }
    [[nodiscard]] static bool decommit_unit(Ring& ring, alloc::HugeUnit const& unit) noexcept {
        return ring.decommit_unit(unit).is_ok();
    }
    [[nodiscard]] static ::fixy::Result<os::PopulateKind, os::Errno>
    fill(Ring& ring, std::uint64_t segment, std::uint64_t part, std::uint64_t parts, std::uint64_t stored) noexcept {
        return ring.fill_segment_part(segment, part, parts, stored);
    }
    [[nodiscard]] static ::fixy::View<std::uint8_t> storage(Ring& ring) noexcept { return ring.storage(); }
};

using Ring = RingOwner::Ring;

[[nodiscard]] Ring ring_or_end() noexcept {
    return alloc::mint_reserved_ring<Record, RingOwner, kCapacity>(kAlloc, alloc::RingRecords{kCapacity},
                                                                   alloc::RingRecords{kSegment})
        .expect("the host reserves and commits a small ring");
}

void test_run_and_wrap() {
    Ring ring = ring_or_end();
    CRUCIBLE_TEST_ASSERT(kTest, ring.capacity() == kCapacity && ring.segment_records() == kSegment
                                    && ring.segment_count() == kCapacity / kSegment);
    ::fixy::FixedArray<Record, 8> run{};
    for (std::uint64_t index = 0; index < 8; ++index)
        run.set(::fixy::Index<8>::check(index).expect("an index of the run"), record_of(index));
    // A run inside the slots.
    RingOwner::put(ring, 4, run.view());
    std::uint64_t front_count = 0;
    std::uint64_t back_count = 0;
    CRUCIBLE_TEST_ASSERT(kTest, is_record_of(RingOwner::first_of_window(ring, 4, 8, front_count, back_count), 0));
    CRUCIBLE_TEST_ASSERT(kTest, front_count == 8 && back_count == 0);
    for (std::uint64_t index = 0; index < 8; ++index)
        CRUCIBLE_TEST_ASSERT(kTest, is_record_of(RingOwner::at(ring, 4 + index), index));
    // A run that the Owner puts into the last slots ends at the last one, and the first slot keeps
    // its record.
    RingOwner::put(ring, 0, run.view().prefix<1>());
    RingOwner::put_inside(ring, kCapacity - 8, RingOwner::Run::of(run.view()));
    for (std::uint64_t index = 0; index < 8; ++index)
        CRUCIBLE_TEST_ASSERT(kTest, is_record_of(RingOwner::at(ring, kCapacity - 8 + index), index));
    CRUCIBLE_TEST_ASSERT(kTest, is_record_of(RingOwner::at(ring, 0), 0));
    // A run at the end of the slots wraps to the first slot: the position of a
    // later lap names the same slots.
    std::uint64_t const position = 3 * kCapacity + kCapacity - 3;
    RingOwner::put(ring, position, run.view());
    for (std::uint64_t index = 0; index < 8; ++index)
        CRUCIBLE_TEST_ASSERT(kTest, is_record_of(RingOwner::at(ring, position + index), index));
    CRUCIBLE_TEST_ASSERT(kTest,
                         is_record_of(RingOwner::first_of_window(ring, position, 8, front_count, back_count), 0));
    CRUCIBLE_TEST_ASSERT(kTest, front_count == 3 && back_count == 5);
    CRUCIBLE_TEST_ASSERT(kTest, is_record_of(RingOwner::first_past_the_end(ring, position, 8), 3));
    CRUCIBLE_TEST_ASSERT(kTest, RingOwner::holds_slot(ring, position));
    Record const outside = record_of(0);
    CRUCIBLE_TEST_ASSERT(kTest, !RingOwner::holds(ring, outside));
    ::fixy::check::expect_dies(
        kTest,
        [&ring] noexcept {
            std::uint64_t count = 0;
            static_cast<void>(RingOwner::first_of_window(ring, 0, kCapacity + 1, count, count));
        },
        ::fixy::TextView{"foundation: contract violation: count <= capacity_.value()"});
    ::fixy::check::pass(kTest, "a run writes its slots, a run at the end wraps, and a window reads them back\n");
}

// The room test: a run that fits beside the kept records gets a room with no
// refresh, a full view asks for one refresh, and a ring that is full at the
// refresh too gives no room and writes nothing.
void test_room_of_a_run() {
    Ring ring = ring_or_end();
    ::fixy::FixedArray<Record, 3> const run{record_of(0), record_of(1), record_of(2)};
    RingOwner::Run const records = RingOwner::Run::of(run.view());
    std::uint64_t refreshes = 0;
    // The last three free slots.
    CRUCIBLE_TEST_ASSERT(kTest, RingOwner::put_beside(ring, kCapacity - 3, 0, 0, records, refreshes));
    CRUCIBLE_TEST_ASSERT(kTest, refreshes == 0 && is_record_of(RingOwner::at(ring, kCapacity - 1), 2));
    // The ring is full, and the refresh frees two slots and then three.
    CRUCIBLE_TEST_ASSERT(kTest, !RingOwner::put_beside(ring, kCapacity, 0, 2, records, refreshes) && refreshes == 1);
    CRUCIBLE_TEST_ASSERT(kTest, RingOwner::at(ring, kCapacity).mark == 0 && "a refused run wrote a record");
    CRUCIBLE_TEST_ASSERT(kTest, RingOwner::put_beside(ring, kCapacity, 0, 3, records, refreshes) && refreshes == 2);
    CRUCIBLE_TEST_ASSERT(kTest, is_record_of(RingOwner::at(ring, kCapacity), 0));
    // A run of one record takes the last free slot, and none past it.
    ::fixy::FixedArray<Record, 1> const one{record_of(7)};
    RingOwner::Run const last = RingOwner::Run::of(one.view());
    CRUCIBLE_TEST_ASSERT(kTest, RingOwner::put_beside(ring, 2 * kCapacity - 1, kCapacity, kCapacity, last, refreshes));
    CRUCIBLE_TEST_ASSERT(kTest, is_record_of(RingOwner::at(ring, 2 * kCapacity - 1), 7));
    CRUCIBLE_TEST_ASSERT(kTest, !RingOwner::put_beside(ring, 2 * kCapacity, kCapacity, kCapacity, last, refreshes));
    ::fixy::check::pass(kTest, "a ring takes only the records that fit beside the kept ones\n");
}

// The write takes the records that the test counted.  The refresh runs between
// the two, and here it gives the name of the run a run of four records after a
// test of one.  The three records past the first one are kept ones, and they
// stay as they were.
void test_run_that_changes_in_its_refresh() {
    Ring ring = ring_or_end();
    ::fixy::FixedArray<Record, 1> kept{};
    for (std::uint64_t position = 0; position < kCapacity; ++position) {
        kept.set(::fixy::index<0>(), record_of(position));
        RingOwner::put(ring, position, kept.view());
    }
    ::fixy::FixedArray<Record, 1> const one{record_of(5000)};
    ::fixy::FixedArray<Record, 4> const four{record_of(6000), record_of(6001), record_of(6002), record_of(6003)};
    CRUCIBLE_TEST_ASSERT(kTest, RingOwner::put_while_the_run_changes(ring, kCapacity, RingOwner::Run::of(one.view()),
                                                                     RingOwner::Run::of(four.view())));
    CRUCIBLE_TEST_ASSERT(kTest, is_record_of(RingOwner::at(ring, kCapacity), 5000));
    for (std::uint64_t position = 1; position < kCapacity; ++position)
        CRUCIBLE_TEST_ASSERT(kTest, is_record_of(RingOwner::at(ring, position), position)
                                        && "a write of one tested record replaced a kept one");
    ::fixy::check::pass(kTest, "a run that changes in its refresh writes the records that the test counted\n");
}

// The doors of a run bound its count, and the mint of a ring refuses fewer
// slots than the type states.
void test_bounds_of_a_run_and_of_a_ring() {
    using Pair = alloc::RingRun<Record, 2>;
    ::fixy::FixedArray<Record, 3> const run{record_of(0), record_of(1), record_of(2)};
    ::fixy::View<Record const> const records = run.view();
    CRUCIBLE_TEST_ASSERT(kTest, Pair::check(records).is_none());
    CRUCIBLE_TEST_ASSERT(kTest, Pair::check(records.prefix_up_to(2)).expect("two records").view().size() == 2);
    CRUCIBLE_TEST_ASSERT(kTest, RingOwner::Run::prefix_of(run.view(), 1).view().size() == 1);
    CRUCIBLE_TEST_ASSERT(kTest, RingOwner::Run::prefix_of(run.view(), 9).view().size() == 3);
    // The count of a run is a number in the bounds of the type, and an empty run
    // has none.
    CRUCIBLE_TEST_ASSERT(kTest, Pair::check(records.prefix_up_to(0)).expect("no record").count().is_none());
    CRUCIBLE_TEST_ASSERT(kTest,
                         Pair::check(records.prefix_up_to(1)).expect("one record").count().expect("one").raw() == 1);
    CRUCIBLE_TEST_ASSERT(kTest,
                         Pair::check(records.prefix_up_to(2)).expect("two records").count().expect("two").raw() == 2);
    ::fixy::check::expect_dies(
        kTest,
        [] noexcept {
            static_cast<void>(alloc::mint_reserved_ring<Record, RingOwner, kCapacity>(
                kAlloc, alloc::RingRecords{kCapacity / 2}, alloc::RingRecords{kSegment}));
        },
        ::fixy::TextView{"foundation: fatal invariant failed: capacity.value() >= Least"});
    ::fixy::check::pass(kTest, "a run holds at most its bound, and a ring at least its own\n");
}

void test_populate_changes_no_record() {
    Ring ring = ring_or_end();
    ::fixy::FixedArray<Record, 1> one{record_of(7)};
    RingOwner::put(ring, 0, one.view());
    for (std::uint64_t segment = 0; segment < ring.segment_count(); ++segment) {
        ::fixy::Result<os::PopulateKind, os::Errno> const answer = ring.populate_segment(segment);
        CRUCIBLE_TEST_ASSERT(kTest, answer.is_ok_and([](os::PopulateKind kind) noexcept {
            return kind != os::PopulateKind::touched;
        }) && "the kernel refused a populate of a segment that the process can write");
    }
    CRUCIBLE_TEST_ASSERT(kTest, is_record_of(RingOwner::at(ring, 0), 7));
    ::fixy::check::pass(kTest, "a populate of each segment touches no page and changes no record\n");
}

// A populate of each part of each segment, in one, two and three parts,
// answers as a populate of the whole segment does and changes no record.
void test_populate_in_parts_changes_no_record() {
    Ring ring = ring_or_end();
    ::fixy::FixedArray<Record, 1> one{record_of(7)};
    RingOwner::put(ring, 0, one.view());
    for (std::uint64_t parts = 1; parts <= 3; ++parts) {
        for (std::uint64_t segment = 0; segment < ring.segment_count(); ++segment) {
            for (std::uint64_t part = 0; part < parts; ++part) {
                ::fixy::Result<os::PopulateKind, os::Errno> const answer =
                    ring.populate_segment_part(segment, part, parts);
                CRUCIBLE_TEST_ASSERT(kTest, answer.is_ok_and([](os::PopulateKind kind) noexcept {
                    return kind != os::PopulateKind::touched;
                }) && "the kernel refused a populate of a part that the process can write");
            }
        }
    }
    CRUCIBLE_TEST_ASSERT(kTest, is_record_of(RingOwner::at(ring, 0), 7));
    ::fixy::check::pass(kTest, "a populate of each part of each segment touches no page and changes no record\n");
}

}  // namespace

CRUCIBLE_I_KNOW_WHAT_IM_DOING("PROBE[takes-write-access]: the test takes the write access of the slots of a ring away")
#include <sys/mman.h>

namespace {

// Gives the bytes read access only, with mprotect, or gives false.
[[nodiscard]] bool make_read_only(::fixy::View<std::uint8_t> bytes) noexcept {
    std::uint8_t* const first = __builtin_addressof(*bytes.get(0).expect("the slots of a ring hold a byte"));
    return ::mprotect(first, bytes.size(), PROT_READ) == 0;
}

}  // namespace
CRUCIBLE_END_I_KNOW_WHAT_IM_DOING

namespace {

// A populate of a segment that the kernel refuses gives the Errno of the
// kernel to the owner, which counts it, and not the answer of the kernel
// floor.  The slots that the process cannot write make a kernel of 5.14 or
// later refuse MADV_POPULATE_WRITE.  qemu user mode takes the advice and
// faults in no page, so the test reads no answer under the emulator.
void test_refused_populate_of_a_segment() {
    if constexpr (CRUCIBLE_TEST_UNDER_EMULATOR != 0) return;
    constexpr os::KernelVersion kFirstPopulateKernel{.major = 5, .minor = 14, .patch = 0};
    if (os::running_kernel() < kFirstPopulateKernel) return;
    Ring ring = ring_or_end();
    CRUCIBLE_TEST_ASSERT(kTest, make_read_only(RingOwner::storage(ring)));
    std::uint64_t refusals = 0;
    for (std::uint64_t segment = 0; segment < ring.segment_count(); ++segment) {
        ::fixy::Result<os::PopulateKind, os::Errno> const answer = ring.populate_segment(segment);
        answer.match([](os::PopulateKind /*kind*/) noexcept {},
                     [&refusals](os::Errno refusal) noexcept {
                         if (refusal == os::Errno::einval) ++refusals;
                     });
    }
    CRUCIBLE_TEST_ASSERT(kTest, refusals == ring.segment_count() && "a refused populate gave no Errno");
    ::fixy::check::pass(kTest, "a populate that the kernel refuses gives its Errno for each segment\n");
}

// A decommit of a segment gives back the whole pages inside its bytes: they
// read zero, the records of the other segments keep their values, and a
// later run writes the segment again.  A segment of 256 records of 24 bytes
// spans 6 KiB, so segment 1 holds one whole page of 4 KiB.
void test_decommit_of_a_segment() {
    Ring ring = ring_or_end();
    ::fixy::FixedArray<Record, 1> one{};
    for (std::uint64_t position = 0; position < kCapacity; ++position) {
        one.set(::fixy::index<0>(), record_of(position));
        RingOwner::put(ring, position, one.view());
    }
    std::uint64_t const page = 4096;
    std::uint64_t const segment_bytes = kSegment * sizeof(Record);
    std::uint64_t const first = (segment_bytes + page - 1) / page * page;
    std::uint64_t const end = (2 * segment_bytes) / page * page;
    CRUCIBLE_TEST_ASSERT(kTest, RingOwner::decommit(ring, 1) == end - first);
    ::fixy::View<std::uint8_t> const bytes = RingOwner::storage(ring);
    for (std::uint64_t offset = first; offset < end; ++offset)
        CRUCIBLE_TEST_ASSERT(kTest, *bytes.get(offset).expect("the byte lies in the ring") == 0);
    for (std::uint64_t position = 0; position < kCapacity; ++position) {
        if (position >= kSegment && position < 2 * kSegment) continue;
        CRUCIBLE_TEST_ASSERT(kTest, is_record_of(RingOwner::at(ring, position), position));
    }
    for (std::uint64_t position = kSegment; position < 2 * kSegment; ++position) {
        one.set(::fixy::index<0>(), record_of(position));
        RingOwner::put(ring, position, one.view());
        CRUCIBLE_TEST_ASSERT(kTest, is_record_of(RingOwner::at(ring, position), position));
    }
    ::fixy::check::pass(kTest, "a decommit zeroes the whole pages of its segment, and no record of another\n");
}

// The fill of a part of a segment gives a frame to each page that holds a byte of the part, and to no other
// page: the first ones with a store, and the others with one call of the kernel.  The answer tells when the
// stores made each page.  A segment of 6 KiB begins and ends inside a page of 4 KiB.
void test_fill_of_a_part_makes_its_pages_alone() {
    // qemu user mode takes the advice and faults in no page, and a kernel below 5.14 does not know it.
    constexpr os::KernelVersion kFirstPopulateKernel{.major = 5, .minor = 14, .patch = 0};
    if (CRUCIBLE_TEST_UNDER_EMULATOR != 0 || os::running_kernel() < kFirstPopulateKernel) return;
    constexpr ::fixy::InitLoadCtx kStartup{::foundation::effects::testing::init()};
    std::uint64_t const page = os::host_page_bytes().raw();
    std::uint64_t const segment_bytes = kSegment * sizeof(Record);
    for (std::uint64_t segment = 0; segment < kCapacity / kSegment; ++segment) {
        for (std::uint64_t parts = 1; parts <= 3; ++parts) {
            for (std::uint64_t stored = 0; stored <= 3; ++stored) {
                std::uint64_t const part = (segment + stored) % parts;
                Ring ring = ring_or_end();
                os::PopulateKind const answer =
                    RingOwner::fill(ring, segment, part, parts, stored).expect("the kernel makes the pages");
                ::fixy::numa::PageNodeCensus const census =
                    ::fixy::numa::census_page_nodes(kStartup, RingOwner::storage(ring))
                        .expect("the kernel gives the node of each page");
                std::uint64_t const start = segment * segment_bytes + part * segment_bytes / parts;
                std::uint64_t const end = segment * segment_bytes + (part + 1) * segment_bytes / parts;
                std::uint64_t const pages = (end + page - 1) / page - start / page;
                CRUCIBLE_TEST_ASSERT(kTest, census.pages() - census.pages_without_node() == pages
                                                && "a fill gave frames to the pages of another part, or too few");
                CRUCIBLE_TEST_ASSERT(
                    kTest, answer == (stored >= pages ? os::PopulateKind::touched : os::PopulateKind::kernel));
            }
        }
    }
    ::fixy::check::pass(kTest, "a fill of a part of a segment makes the pages of the part alone\n");
}

// The stores of a fill lie inside the segment, so the records of the segments beside it keep their values, also
// in a page that two segments share.
void test_fill_of_a_part_changes_no_other_segment() {
    Ring ring = ring_or_end();
    ::fixy::FixedArray<Record, 1> one{};
    for (std::uint64_t position = 0; position < kCapacity; ++position) {
        one.set(::fixy::index<0>(), record_of(position));
        RingOwner::put(ring, position, one.view());
    }
    for (std::uint64_t part = 0; part < 2; ++part)
        static_cast<void>(RingOwner::fill(ring, 1, part, 2, 2));
    for (std::uint64_t position = 0; position < kCapacity; ++position) {
        if (position >= kSegment && position < 2 * kSegment) continue;
        CRUCIBLE_TEST_ASSERT(kTest, is_record_of(RingOwner::at(ring, position), position)
                                        && "a fill wrote into a record of another segment");
    }
    ::fixy::check::expect_dies(
        kTest, [&ring] noexcept { static_cast<void>(RingOwner::fill(ring, kCapacity / kSegment, 0, 1, 1)); },
        ::fixy::TextView{"foundation: contract violation: segment < segment_count()"});
    ::fixy::check::pass(kTest, "a fill of each part of a segment changes no record of another one\n");
}

// The flag of the writer and the count of the records that read back wrong.
constinit ::fixy::Atomic<bool> shared_is_writing{true};
constinit ::fixy::Atomic<std::uint64_t> shared_bad_records{0};
constexpr std::uint64_t kLaps = 64;

// The populate thread: each segment again and again, while the writer runs.
template <::foundation::brand::IsBrand Brand>
struct Populater {
    ::fixy::Ref<Ring, Brand> shared_ring;

    void operator()() const noexcept {
        Ring& ring = *shared_ring;
        while (shared_is_writing.load_acquire()) {
            for (std::uint64_t segment = 0; segment < ring.segment_count(); ++segment)
                static_cast<void>(ring.populate_segment(segment));
        }
    }
};

// The writer thread: one record at each position of kLaps laps, each read back
// after its write.
template <::foundation::brand::IsBrand Brand>
struct Writer {
    ::fixy::Ref<Ring, Brand> shared_ring;

    void operator()() const noexcept {
        Ring& ring = *shared_ring;
        ::fixy::FixedArray<Record, 1> one{};
        for (std::uint64_t position = 0; position < kLaps * kCapacity; ++position) {
            one.set(::fixy::index<0>(), record_of(position));
            RingOwner::put(ring, position, one.view());
            if (!is_record_of(RingOwner::at(ring, position), position))
                static_cast<void>(shared_bad_records.fetch_add_acq_rel(1));
        }
        shared_is_writing.store_release(false);
    }
};

void test_populate_while_a_writer_wraps() {
    ::foundation::core::Immortal<Ring> held_ring{};
    auto const shared_ring = held_ring.fill(ring_or_end());
    Populater populater{shared_ring};
    Writer writer{shared_ring};
    ::fixy::BgLoadCtx const bg{::foundation::effects::testing::bg()};
    ::fixy::thread::run_joined_raw_probe(bg, kTest, "a populate thread and a writer thread share one ring on purpose",
                                         ::fixy::thread::ThreadOptions{}, std::move(populater), std::move(writer))
        .expect("the host starts the two threads of the test");
    CRUCIBLE_TEST_ASSERT(kTest, shared_bad_records.load_acquire() == 0 && "a record read back changed after its write");
    ::fixy::check::pass(kTest, "a populate on a second thread loses no record of a writer that wraps the ring\n");
}

}  // namespace

namespace {

// A record that is not trivially copyable: its copy constructor counts the
// copies of the value in the copy.  The ring copy-constructs such a record in
// its slot, so a record that it holds counts one copy more than its source.
// A copy of the bytes would keep the count of the source.
struct CountedRecord {
    std::uint64_t value = 0;
    std::uint64_t copies = 0;

    CountedRecord() noexcept = default;
    explicit CountedRecord(std::uint64_t written) noexcept : value{written} {}
    CountedRecord(CountedRecord const& source) noexcept : value{source.value}, copies{source.copies + 1} {}
    CountedRecord& operator=(CountedRecord const& source) noexcept = default;
    ~CountedRecord() = default;
};

// The owner of the ring of counted records.
struct CountedOwner {
    using Ring = alloc::ReservedRing<CountedRecord, CountedOwner, 4>;

    static void put(Ring& ring, std::uint64_t position, ::fixy::View<CountedRecord const, 4> run) noexcept {
        ring.put_run(position, alloc::RingRun<CountedRecord, 4>::of(run));
    }
    // The value and the count of copies of the record in the slot of position.
    // A copy of the record would count one more copy, so the doors give the
    // two words.
    [[nodiscard]] static std::uint64_t value_at(Ring const& ring, std::uint64_t position) noexcept {
        return ring.at(position).value;
    }
    [[nodiscard]] static std::uint64_t copies_at(Ring const& ring, std::uint64_t position) noexcept {
        return ring.at(position).copies;
    }
};

void test_copy_construct_of_a_record_that_is_not_trivially_copyable() {
    CountedOwner::Ring ring = alloc::mint_reserved_ring<CountedRecord, CountedOwner, 4>(
                                  kAlloc, alloc::RingRecords{kCapacity}, alloc::RingRecords{kSegment})
                                  .expect("the host reserves and commits a small ring");
    ::fixy::FixedArray<CountedRecord, 4> run{};
    for (std::uint64_t index = 0; index < 4; ++index)
        run.set(::fixy::Index<4>::check(index).expect("an index of the run"), CountedRecord{index + 1});
    std::uint64_t const source_copies = (*run.view().get(0).expect("the run holds a record")).copies;
    // A run inside the slots, and a run that wraps to the first slot.
    CountedOwner::put(ring, 8, run.view());
    CountedOwner::put(ring, kCapacity - 2, run.view());
    for (std::uint64_t index = 0; index < 4; ++index) {
        std::uint64_t const inside = 8 + index;
        std::uint64_t const wrapped = kCapacity - 2 + index;
        CRUCIBLE_TEST_ASSERT(kTest, CountedOwner::value_at(ring, inside) == index + 1
                                        && CountedOwner::copies_at(ring, inside) == source_copies + 1);
        CRUCIBLE_TEST_ASSERT(kTest, CountedOwner::value_at(ring, wrapped) == index + 1
                                        && CountedOwner::copies_at(ring, wrapped) == source_copies + 1);
    }
    ::fixy::check::pass(kTest, "the ring copy-constructs each record that is not trivially copyable, in each part\n");
}

// A ring whose segments from 2 up to 20 can take huge pages.  The records take 24 MiB and a segment
// 768 KiB, so the slots start 512 KiB after the first byte, and the first two segments end at the
// first border of 2 MiB.  Segment 19 ends at 15.5 MiB, so the units go up to 14 MiB.  No populate
// changes a record.
void test_units_of_huge_pages() {
    constexpr std::uint64_t kRecords = std::uint64_t{1} << 20;
    constexpr std::uint64_t kLarge = std::uint64_t{1} << 15;
    constexpr std::size_t kMiB = std::size_t{1} << 20;
    const auto ring_of = [](::fixy::Option<alloc::HugeSegments> huge) noexcept {
        return alloc::mint_reserved_ring<Record, RingOwner, kCapacity>(kAlloc, alloc::RingRecords{kRecords},
                                                                       alloc::RingRecords{kLarge}, huge)
            .expect("the host reserves 24 MiB");
    };
    Ring ring =
        ring_of(::fixy::some(alloc::HugeSegments{.first = alloc::RingSegments{2}, .end = alloc::RingSegments{20}}));
    CRUCIBLE_TEST_ASSERT(kTest, RingOwner::storage(ring).size() == kRecords * sizeof(Record) + kMiB / 2);
    const ::fixy::FixedArray<Record, 1> written{record_of(3)};
    const ::fixy::FixedArray<std::uint64_t, 4> positions{0, 2 * kLarge, 4 * kLarge - 1, kRecords - 1};
    for (const std::uint64_t position : positions)
        RingOwner::put(ring, position, written.view());

    // Only the first segment of a unit that goes on in a later segment tells of its page.
    const auto tells = [&ring](std::uint64_t segment) noexcept {
        CRUCIBLE_TEST_ASSERT(kTest, ring.populate_segment(segment).is_ok());
        return ring.has_huge_page(segment).is_some();
    };
    CRUCIBLE_TEST_ASSERT(kTest, !tells(0) && !tells(1) && "a small segment takes no huge page");
    CRUCIBLE_TEST_ASSERT(kTest, tells(2) == ring.takes_huge_pages() && tells(4) == ring.takes_huge_pages());
    CRUCIBLE_TEST_ASSERT(kTest, !tells(3) && "segment 3 is not the first one of its unit");
    CRUCIBLE_TEST_ASSERT(kTest, !tells(9) && "segment 9 ends with its unit");
    CRUCIBLE_TEST_ASSERT(kTest, !tells(19) && !tells(20) && !tells(kRecords / kLarge - 1));
    for (const std::uint64_t position : positions)
        CRUCIBLE_TEST_ASSERT(kTest, is_record_of(RingOwner::at(ring, position), 3));

    // Segment 4 begins at 3.5 MiB and ends at 4.25 MiB.  Its unit starts at 4 MiB, and segment 7 is the
    // last one that starts before 6 MiB.  The give-back of the unit ends the records in it, and the
    // records of the segments in other units stay.
    CRUCIBLE_TEST_ASSERT(kTest, ring.unit_of(1).is_none() && ring.unit_of(19).is_none());
    for (const alloc::HugeUnit unit : ring.unit_of(4)) {
        CRUCIBLE_TEST_ASSERT(kTest, unit.start.raw() == 4 * kMiB && unit.first == 4 && unit.end == 8);
        RingOwner::put(ring, 5 * kLarge, written.view());
        CRUCIBLE_TEST_ASSERT(kTest, RingOwner::decommit_unit(ring, unit));
        CRUCIBLE_TEST_ASSERT(kTest, RingOwner::at(ring, 5 * kLarge).mark == 0 && "a page of the unit stayed");
    }
    for (const std::uint64_t position : positions)
        CRUCIBLE_TEST_ASSERT(kTest, is_record_of(RingOwner::at(ring, position), 3));

    // A ring with no such segments takes no huge page.
    Ring plain = ring_of(::fixy::none);
    CRUCIBLE_TEST_ASSERT(kTest, plain.populate_segment(5).is_ok() && plain.has_huge_page(5).is_none());
    CRUCIBLE_TEST_ASSERT(kTest, !plain.takes_huge_pages() && plain.unit_of(5).is_none());
    CRUCIBLE_TEST_ASSERT(kTest, RingOwner::storage(plain).size() == kRecords * sizeof(Record));
    ::fixy::check::pass(kTest, "  the units of the huge pages: PASSED\n");
}

}  // namespace

int main() {
    test_run_and_wrap();
    test_units_of_huge_pages();
    test_room_of_a_run();
    test_run_that_changes_in_its_refresh();
    test_bounds_of_a_run_and_of_a_ring();
    test_copy_construct_of_a_record_that_is_not_trivially_copyable();
    test_populate_changes_no_record();
    test_populate_in_parts_changes_no_record();
    test_refused_populate_of_a_segment();
    test_decommit_of_a_segment();
    test_fill_of_a_part_makes_its_pages_alone();
    test_fill_of_a_part_changes_no_other_segment();
    test_populate_while_a_writer_wraps();
    return 0;
}
