// The ring of foundation/alloc/ReservedRing.h.
//
// A run that fits writes its slots, and a run at the end of the slots wraps
// to the first slot.  A window reads the written records back, and a record
// of the ring lies in it.  A record that is not trivially copyable is
// copy-constructed in its slot, and each other record goes in one copy of
// the run.  The segments split the slots, and a populate of
// each segment changes no record.  A populate that the kernel refuses gives
// its Errno.  A decommit of a segment zeroes only the
// whole pages inside it.  Two threads: one writes laps of the ring
// while the other populates each segment at the same time, and each record
// reads back after its write, with no zero byte in it.  The tsan preset runs
// the test, so a populate that wrote a byte of a slot would race the writer.

#include <foundation/alloc/ReservedRing.h>

#include <fixy/Core.h>
#include <fixy/Ctx.h>
#include <fixy/check/Check.h>
#include <fixy/os/ThreadTasks.h>
#include <foundation/Quarantine.h>
#include <foundation/core/Immortal.h>
#include <foundation/effects/Effect.h>
#include <foundation/os/KernelFloor.h>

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

// The owner of the rings of the test: the one class that reaches the doors of
// the Owner.
struct RingOwner {
    using Ring = alloc::ReservedRing<Record, RingOwner>;

    static void put(Ring& ring, std::uint64_t position, ::fixy::View<Record const> run) noexcept {
        ring.put_run(position, run);
    }
    // The first record of the window of count records from position, and the
    // count of the window.
    [[nodiscard]] static Record first_of_window(Ring const& ring, std::uint64_t position, std::uint64_t count,
                                                std::uint64_t& window_count) noexcept {
        ::fixy::View<Record const> const records = ring.window(position, count);
        window_count = records.size();
        return *records.get(0).expect("a window of the test holds a record");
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
    [[nodiscard]] static ::fixy::View<std::uint8_t> storage(Ring& ring) noexcept { return ring.storage(); }
};

using Ring = RingOwner::Ring;

constexpr std::uint64_t kCapacity = 1024;
constexpr std::uint64_t kSegment = 256;

[[nodiscard]] Ring ring_or_end() noexcept {
    return alloc::mint_reserved_ring<Record, RingOwner>(kAlloc, alloc::RingRecords{kCapacity},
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
    std::uint64_t window_count = 0;
    CRUCIBLE_TEST_ASSERT(kTest, is_record_of(RingOwner::first_of_window(ring, 4, 8, window_count), 0));
    CRUCIBLE_TEST_ASSERT(kTest, window_count == 8);
    for (std::uint64_t index = 0; index < 8; ++index)
        CRUCIBLE_TEST_ASSERT(kTest, is_record_of(RingOwner::at(ring, 4 + index), index));
    // A run at the end of the slots wraps to the first slot: the position of a
    // later lap names the same slots.
    std::uint64_t const position = 3 * kCapacity + kCapacity - 3;
    RingOwner::put(ring, position, run.view());
    for (std::uint64_t index = 0; index < 8; ++index)
        CRUCIBLE_TEST_ASSERT(kTest, is_record_of(RingOwner::at(ring, position + index), index));
    CRUCIBLE_TEST_ASSERT(kTest, is_record_of(RingOwner::first_of_window(ring, 0, 5, window_count), 3));
    CRUCIBLE_TEST_ASSERT(kTest, RingOwner::holds_slot(ring, position));
    Record const outside = record_of(0);
    CRUCIBLE_TEST_ASSERT(kTest, !RingOwner::holds(ring, outside));
    ::fixy::check::pass(kTest, "a run writes its slots, a run at the end wraps, and a window reads them back\n");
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
    using Ring = alloc::ReservedRing<CountedRecord, CountedOwner>;

    static void put(Ring& ring, std::uint64_t position, ::fixy::View<CountedRecord const> run) noexcept {
        ring.put_run(position, run);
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
    CountedOwner::Ring ring = alloc::mint_reserved_ring<CountedRecord, CountedOwner>(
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

}  // namespace

int main() {
    test_run_and_wrap();
    test_copy_construct_of_a_record_that_is_not_trivially_copyable();
    test_populate_changes_no_record();
    test_populate_in_parts_changes_no_record();
    test_refused_populate_of_a_segment();
    test_decommit_of_a_segment();
    test_populate_while_a_writer_wraps();
    return 0;
}
