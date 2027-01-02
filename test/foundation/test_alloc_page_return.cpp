// The give-back of the free pages of a heap whose chunks hold live blocks (the
// free pages of foundation/alloc/FreePages.h), through the testing door of the
// page step.
//
//   - For each of the 64 classes, one block of ten stays live.  The first step
//     gives no page back.  After the second step, no page that only free blocks
//     used has a frame, and each page of a live block has one and holds its
//     bytes.  After the release of the live blocks and two more steps, no page of
//     the class has a frame.
//   - A live block on each second page keeps its bytes over four steps, and only
//     the pages between them go back.
//   - A page that a take used between two steps waits one more step, and it goes
//     back again after a later use.  The same holds for each page of a slab that
//     goes full between the two steps, also when another thread gives each block of
//     it back in one envelope.
//   - A refused decommit keeps its page, and the step after the refusal gives it
//     back.  When the kernel refuses some runs of a list or of a box, two later steps give
//     these runs back and ask for no other one.  The same holds for a list that is full in
//     the middle of a chunk.
//   - A slice gives back at most the runs of its bound, and the slices of one step
//     end where one step with no bound ends, also while the kernel refuses.
//   - A step that stops at the first unit of the first chunk goes on from there.
//   - A step over chunks of live blocks walks none of them.  After a give into them it
//     walks them until each free page went back, and then none again.
//   - A slice stops at a run in the middle of a chunk.  A page that is free for its first
//     step keeps its frame up to the next step, before the stop and in the unit of the run.
//   - A flip in the middle of a step starts the next step after the rest, with no tick.
//   - A step on a host with pages of 16 KiB or of 64 KiB gives only whole ones back.  A use of
//     a part of such a page counts for the whole page.
//   - The same Philox order of takes and releases gives the same addresses with
//     steps and flips of the purge in the middle and with none, and each live block
//     keeps its bytes.
//   - A heap runs one step of its own for each flip of the purge epoch, from its
//     next slow path on, and none with no flip.  It needs no tick for it.  The end of a
//     task starts the step too.  A flip that the purger does not tell the heaps starts none.
//   - One slice of a heap gives back at most 16 MiB of whole free chunks, one run for each
//     chunk, and the next slices give the rest.  With a live block on each second page, a slow
//     path gives back exactly the runs of one slice, also when a flip comes before each one.
//   - A heap with kBusyHeapPaths slow paths between two looks that find a flip gives back the
//     runs of a smaller slice of one chunk, and a heap with one slow path less does not.  The
//     heap of a thread before its second such look counts as busy.  The end of a task runs
//     the slice for the pace of the heap, and the end of a thread runs a large one.
//   - In a process with no call for many ranges, a slice gives fewer runs back, and one of a
//     busy heap gives one.  The next list after ask_again_for_ranges finds the call again.
//   - Threads that each end before their first tick give the free pages of their
//     heap back, one slice at the end of each thread.
//   - A tick gives the empty chunks past the kept ones to the source, the highest
//     ones, and the same takes lie in the same chunks again.
//   - A chunk that comes back with the frames of its last owner loses the ones that
//     no slab holds.
//   - Flips, steps and ticks inside an open HeapScope leave the heap with its thread
//     and each live block of the scope as it was.
//   - After a phase of many blocks ends in a random order, three flips give each page of
//     it back, also the pages of a chunk that the heap gives up between two flips.
//   - Four heaps with their chunks in one extent give pages back at the same time.  The tsan
//     preset runs it with no suppression.
//   - Beside a purger that serves the boxes, a slow heap makes no call, and each look of the
//     purger gives the runs of each box back, with one call for a full box.  The addresses stay the
//     same with a purger that looks soon, late, or only up to the middle of the order.
//   - While each box waits for the purger, the heap gives the next slices back itself.  So a thread that
//     sleeps after a burst of slow paths keeps no more pages than with own calls.
//   - With 2,000, 100 and 10 slow paths a second, the free pages of a heap go back beside the
//     purger of the process as soon as with own calls of the heap, in planted time.
//   - A take of a page of a box keeps its bytes, for each kind of slab.  A chunk leaves the boxes
//     before it leaves the heap, and the end of a thread empties the boxes.
//   - No page lies in two boxes, and a box that came back takes the next runs beside the full ones.
//   - A take of a page in a call that runs waits for its end, and each other box comes back to the heap
//     first.  A box of a purger that ended and a box of the parent of a fork wait for nobody, and the
//     heap makes the call.
//   - After a flip, the purger looks at the boxes early only when a page is due or a step goes on.
//   - Two heaps keep their bytes beside a purger that looks at the boxes with no pause.
//
// The test reads the frames of a page in /proc/self/pagemap: a page has a frame
// when it is present or in the swap.  It looks only at pages that its blocks used,
// so a host that gives huge pages with no advice changes no answer.

#include <foundation/alloc/ChunkMap.h>
#include <foundation/alloc/FreePages.h>
#include <foundation/alloc/HeapState.h>
#include <foundation/alloc/Layout.h>
#include <foundation/alloc/Metadata.h>
#include <foundation/alloc/Outbox.h>
#include <foundation/alloc/Purge.h>
#include <foundation/alloc/Root.h>
#include <foundation/alloc/RunBox.h>
#include <foundation/alloc/Window.h>
#include <foundation/heap/HeapScope.h>
#include <foundation/heap/RawHeap.h>
#include <foundation/heap/RootTesting.h>

#include <fixy/Core.h>
#include <fixy/Ctx.h>
#include <fixy/check/Check.h>
#include <fixy/os/ChunkPurger.h>
#include <fixy/os/ChunkSourceTesting.h>
#include <fixy/os/ClockPlant.h>
#include <fixy/os/Pages.h>
#include <fixy/os/Process.h>
#include <fixy/os/Sched.h>
#include <fixy/os/ThreadTasks.h>
#include <fixy/os/Time.h>
#include <foundation/algebra/lattices/AffinityLattice.h>
#include <foundation/core/CallRef.h>
#include <foundation/core/Compare.h>
#include <foundation/core/Philox.h>
#include <foundation/core/Report.h>
#include <foundation/effects/Effect.h>
#include <foundation/os/ChildProcess.h>
#include <foundation/os/Errno.h>
#include <foundation/os/PageSource.h>
#include <foundation/os/Vdso.h>

#include "../door_keys.h"
#include "../filtered_call.h"
#include "../test_part.h"
#include "chunk_frames.h"
#include "test_purger.h"
#include "this_cpu.h"

#include <cstddef>
#include <cstdint>
#include <utility>

namespace {

namespace alloc = ::foundation::alloc;
namespace core = ::foundation::core;
namespace os = ::foundation::os;

using ::fixy::TestRunnerCtx;
using ::fixy::check::pass;
using alloc::PageReturn;
using ::foundation::heap::RawHeap;
using ::foundation::heap::RootTesting;

[[nodiscard]] TestRunnerCtx test_ctx() noexcept { return TestRunnerCtx{::foundation::effects::testing::test()}; }

constexpr std::uint64_t kPageBytes = std::uint64_t{1} << alloc::kPageShift;

// The blocks of one class in a test: about kClassBytes of them, at least
// kFewestBlocks and at most kMostBlocks.
constexpr std::size_t kClassBytes = std::size_t{512} << 10;
constexpr std::size_t kFewestBlocks = 6;
constexpr std::size_t kMostBlocks = 8192;
// The chunks that the blocks of one class can lie in.
constexpr std::size_t kMostChunks = 32;

using BlockIndex = core::Index<kMostBlocks>;
using ChunkOrdinal = core::Index<kMostChunks>;

// The box that a slice fills first.
constexpr alloc::BoxPlace kFirstBox{core::StaticIndex<0>{}};
constexpr alloc::BoxPlace kLastBox{core::StaticIndex<alloc::kBoxesOfHeap - 1>{}};

// The class of a value of 1 to 64.
[[nodiscard]] alloc::SizeClass class_of(std::uint32_t value) noexcept {
    return alloc::SizeClass::check(core::narrow<std::uint8_t>(value).expect("a class of the test fits a byte"))
        .expect("a class of the test lies in 1 to 64");
}

[[nodiscard]] std::size_t blocks_of(alloc::SizeClass size_class) noexcept {
    return core::clamp(kClassBytes / alloc::slot_bytes(size_class).raw(), core::bounds<kFewestBlocks, kMostBlocks>());
}

[[nodiscard]] std::uint64_t window_base() noexcept {
    return static_cast<std::uint64_t>(alloc::alloc_root_.window(alloc::kHostWindow).base());
}

// What the blocks of a test do with a page of a chunk.
struct PageUse final {
    bool is_used = false;
    bool is_live = false;
};

// The uses of the pages of the chunks of a test.
struct PageUses final {
    core::FixedArray<std::uint64_t, kMostChunks> chunks{};
    core::FixedArray<core::FixedArray<PageUse, alloc::kPagesPerChunk>, kMostChunks> pages{};
    std::size_t count = 0;

    // The place of a chunk, which the first call for it takes.  Complexity: O(n)
    // for n chunks.
    [[nodiscard]] ChunkOrdinal ordinal_of(std::uint64_t chunk) noexcept {
        for (std::size_t raw = 0; raw < count; ++raw) {
            ChunkOrdinal const ordinal = ChunkOrdinal::check(raw).expect("an ordinal below the count");
            if (chunks.at(ordinal) == chunk) return ordinal;
        }
        ChunkOrdinal const added = ChunkOrdinal::check(count).expect("the blocks of a class lie in few chunks");
        chunks.set(added, chunk);
        pages.set(added, core::FixedArray<PageUse, alloc::kPagesPerChunk>{});
        ++count;
        return added;
    }

    // Marks each page of a block.
    void mark(std::uint64_t offset, std::uint64_t bytes, bool is_live) noexcept {
        ChunkOrdinal const ordinal = ordinal_of(offset >> alloc::kChunkShift);
        core::FixedArray<PageUse, alloc::kPagesPerChunk> uses = pages.at(ordinal);
        std::uint64_t const last_page = (offset + bytes - 1) >> alloc::kPageShift;
        for (std::uint64_t page = offset >> alloc::kPageShift; page <= last_page; ++page) {
            alloc::ChunkPageIndex const index = alloc::ChunkPageIndex::mask(page);
            uses.set(index, PageUse{.is_used = true, .is_live = is_live || uses.at(index).is_live});
        }
        pages.set(ordinal, uses);
    }
};

// The notes of a test.  Their storage can come from the heap under test, so the
// notes are larger than each slot, and their storage is a span of its own.
struct Notes final {
    core::FixedArray<alloc::AddressWord, kMostBlocks> blocks{};
    core::FixedArray<std::uint8_t, kMostBlocks> classes{};
    core::FixedArray<std::uint8_t, kMostBlocks> stamps{};
    // The blocks of the PageRuns of the notes.
    std::size_t taken = 0;
    PageUses uses{};
    core::FixedArray<std::uint8_t, alloc::kLargestSlotBytes> more_than_a_slot{};
};

[[nodiscard]] BlockIndex block_at(std::size_t raw) noexcept {
    return BlockIndex::check(raw).expect("a block of the test lies below kMostBlocks");
}

// The slow paths of a whole step of a heap of a test: a tick, and a slice for each
// of at most 64 runs.
constexpr std::uint64_t kStepSlowPaths = alloc::kHeapTickPeriod + 64 * alloc::kPageSliceGap;

// The class of the blocks of the slow paths.  Its slots are 1 KiB, so its bin holds 16 of them.  A bin
// of the smallest class holds 128, and then each slow path costs eight times as many takes and releases.
constexpr alloc::SizeClass kSlowPathClass = alloc::SizeClass::constant<20>();

// The heap of the calling thread, with the raw doors of the engine.
class TestHeap final {
public:
    TestHeap() noexcept : heap_{alloc::claim_thread_heap(::foundation::effects::testing::test().alloc)} {}

    // The offset of a block from the base of the window.
    [[nodiscard]] static std::uint64_t offset_of(alloc::AddressWord block) noexcept {
        return static_cast<std::uint64_t>(block) - window_base();
    }

    [[nodiscard]] alloc::AddressWord take(alloc::SizeClass size_class) noexcept {
        return RawHeap::allocate(::foundation::effects::testing::test(), heap_, size_class);
    }
    void release(alloc::SizeClass size_class, alloc::AddressWord block) noexcept {
        RawHeap::release(::foundation::effects::testing::test(), heap_, size_class, block);
    }
    // A block of any heap, back to the heap of its chunk.
    void release_any(alloc::SizeClass size_class, alloc::AddressWord block) noexcept {
        RawHeap::release_any(::foundation::effects::testing::test(), heap_, size_class, block);
    }
    void flush() noexcept { heap_.flush_bins(); }

    // One slice of a step.
    [[nodiscard]] alloc::PageCursor step_slice(alloc::PageCursor from, alloc::PageSliceBound bound) noexcept {
        return RawHeap::step_pages(::foundation::effects::testing::test(), heap_, from, bound);
    }
    // One step with no bound, as on a host with such pages.
    void step_on(alloc::HostPage host) noexcept {
        CRUCIBLE_TEST_ASSERT(test_ctx(), !RawHeap::step_pages(::foundation::effects::testing::test(), heap_,
                                                              alloc::PageCursor{}, alloc::kWholePageStep, host)
                                              .has_rest());
    }
    // True when a step on such a host walks a chunk that is not the last one.  The slice can walk one
    // chunk, and it stops after it.
    [[nodiscard]] bool walks_a_chunk_on(alloc::HostPage host) noexcept {
        constexpr alloc::PageSliceBound kOneChunk{.map_entries = alloc::kWholePageStep.map_entries,
                                                  .chunks = 1,
                                                  .runs = alloc::kWholePageStep.runs,
                                                  .pages = alloc::kWholePageStep.pages};
        return RawHeap::step_pages(::foundation::effects::testing::test(), heap_, alloc::PageCursor{}, kOneChunk, host)
            .has_rest();
    }
    // One step with no bound.
    void step() noexcept {
        CRUCIBLE_TEST_ASSERT(test_ctx(), !step_slice(alloc::PageCursor{}, alloc::kWholePageStep).has_rest());
    }

    // Takes and releases blocks of kSlowPathClass until the heap counted count
    // more slow paths.  The last releases add at most some more.
    void run_slow_paths(std::uint64_t count) noexcept {
        std::uint64_t const target = heap_.ticks().word() + count;
        core::FixedArray<alloc::AddressWord, kSlowPathBlocks> taken{};
        while (heap_.ticks().word() < target) {
            for (core::Index<kSlowPathBlocks> const index : core::IndexRange<kSlowPathBlocks>{}) {
                taken.set(index, take(kSlowPathClass));
            }
            for (core::Index<kSlowPathBlocks> const index : core::IndexRange<kSlowPathBlocks>{}) {
                release(kSlowPathClass, taken.at(index));
            }
        }
    }
    // Takes blocks of kSlowPathClass until the heap counted one more slow path.  The heap
    // keeps them, because their release could be a second slow path.
    void run_one_slow_path() noexcept {
        std::uint64_t const before = heap_.ticks().word();
        while (heap_.ticks().word() == before)
            static_cast<void>(kept_.append(take(kSlowPathClass)).expect("few slow paths empty few bins"));
    }
    // Keeps a block on each page that run_slow_paths uses, so its work leaves no page free.
    void keep_the_small_pages() noexcept {
        constexpr std::size_t kBlocksOfPage =
            (std::size_t{1} << alloc::kPageShift) / alloc::slot_bytes(kSlowPathClass).raw();
        core::FixedArray<alloc::AddressWord, 2 * kSlowPathBlocks> taken{};
        for (core::Index<2 * kSlowPathBlocks> const index : core::IndexRange<2 * kSlowPathBlocks>{})
            taken.set(index, take(kSlowPathClass));
        for (core::Index<2 * kSlowPathBlocks> const index : core::IndexRange<2 * kSlowPathBlocks>{}) {
            if (index.raw() % kBlocksOfPage == 0) {
                static_cast<void>(kept_.append(taken.at(index)).expect("the list has a place for each block"));
            } else {
                release(kSlowPathClass, taken.at(index));
            }
        }
        flush();
    }
    void release_kept() noexcept {
        while (kept_.size() != 0)
            release(kSlowPathClass, kept_.take_last().expect("the list holds a block"));
    }

    // Runs slow paths until the last tick is some slow paths ago.  A test with fewer
    // slow paths than a period then runs with no tick, so no empty chunk leaves the
    // heap in the middle of it.
    void run_to_the_next_tick() noexcept {
        run_slow_paths(alloc::kHeapTickPeriod - heap_.ticks().word() % alloc::kHeapTickPeriod);
    }
    // Runs slow paths until the heap counted count of them since its claim, and no one more.
    void run_to_slow_path(std::uint64_t count) noexcept {
        CRUCIBLE_TEST_ASSERT(test_ctx(), heap_.ticks().word() + kMostRoundPaths < count);
        run_slow_paths(count - kMostRoundPaths - heap_.ticks().word());
        while (heap_.ticks().word() < count)
            run_flushed_slow_path();
    }
    // Runs slow paths until a later tick is count of them away, and no one more.
    void run_up_to_a_tick(std::uint64_t count) noexcept {
        std::uint64_t const next = (count_ticks() + 1) * alloc::kHeapTickPeriod - count;
        bool const has_room = heap_.ticks().word() + kMostRoundPaths < next;
        run_to_slow_path(has_room ? next : next + alloc::kHeapTickPeriod);
    }
    // Runs one slow path, and leaves one block in the bins of the heap.  A take from an empty bin is
    // one slow path, and the release after it finds room in the bin.
    void run_flushed_slow_path() noexcept {
        std::uint64_t const before = heap_.ticks().word();
        heap_.flush_bins();
        release(kSlowPathClass, take(kSlowPathClass));
        CRUCIBLE_TEST_ASSERT(test_ctx(), heap_.ticks().word() == before + 1);
    }
    [[nodiscard]] std::uint64_t count_slow_paths() const noexcept { return heap_.ticks().word(); }
    // The count of the ticks that the heap ran.
    [[nodiscard]] std::uint64_t count_ticks() const noexcept { return heap_.ticks().word() / alloc::kHeapTickPeriod; }
    // Lets the step of the last flip end, and runs to the next tick.  A flip starts a
    // step of the heap itself.  A test that counts steps settles first, so no step of
    // the heap falls between the steps of the test.  A heap that a thread adopts can
    // have any phase, and its last step can be older than the last flip.
    void settle() noexcept {
        run_slow_paths(kStepSlowPaths);
        run_to_the_next_tick();
    }
    // Settles after a flip.  The heap is not busy at the next flip, when the test has fewer than
    // a tick period of slow paths before it.
    void settle_slow() noexcept {
        static_assert(kStepSlowPaths + 2 * alloc::kHeapTickPeriod + 2 * kMostRoundPaths < alloc::kBusyHeapPaths);
        TestPurger::flip();
        settle();
    }

    // The counts of the heap.  The test ends when the heap counts its chunks or its
    // empty chunks wrong.
    [[nodiscard]] alloc::HeapCensus census() const noexcept {
        alloc::HeapCensus const counts = heap_.census();
        CRUCIBLE_TEST_ASSERT(test_ctx(), counts.wrong_chunk_counts().raw() == 0);
        CRUCIBLE_TEST_ASSERT(test_ctx(), counts.boxed_units_with_no_mark().raw() == 0);
        return counts;
    }
    [[nodiscard]] std::size_t count_empty_chunks() const noexcept {
        alloc::HeapCensus const counts = census();
        return counts.chunks().raw() - counts.chunks_with_taken_slots().raw();
    }

    // Lends one box of the heap to visit, and gives the value of visit.  Most cases have few runs, so their
    // runs are in the first box.
    template <class Visit>
    auto with_run_box(Visit const& visit, alloc::BoxPlace place = kFirstBox) noexcept {
        return RawHeap::with_run_boxes(::foundation::effects::testing::test(), heap_,
                                       [&visit, place](alloc::HeapBoxes& boxes) noexcept {
                                           return ::foundation::linear::call_lent(visit, boxes.at(place));
                                       });
    }
    // True while runs of the heap have no answer, and true while a box has runs (the late answer of
    // foundation/alloc/RunBox.h).
    [[nodiscard]] bool has_open_box() const noexcept {
        return RawHeap::has_open_box(::foundation::effects::testing::test(), heap_);
    }
    [[nodiscard]] bool has_filled_box() const noexcept {
        return RawHeap::has_filled_box(::foundation::effects::testing::test(), heap_);
    }
    // Leaves the count of a slow path in the empty boxes, as an ended heap that had this slot before leaves one.
    void plant_a_spent_call(std::uint64_t path) noexcept {
        CRUCIBLE_TEST_ASSERT(test_ctx(), !has_open_box());
        RawHeap::with_run_boxes(::foundation::effects::testing::test(), heap_,
                                [path](alloc::HeapBoxes& boxes) noexcept {
                                    boxes.spend_call(alloc::SlowPath{core::wrapping_narrow<std::uint32_t>(path)});
                                });
    }
    // The boxes with runs that wait for the purger.
    [[nodiscard]] std::size_t count_waiting_boxes() noexcept {
        std::size_t count = 0;
        for (alloc::BoxPlace const place : core::IndexRange<alloc::kBoxesOfHeap>{}) {
            bool const is_waiting = with_run_box(
                [](alloc::RunBox& box) noexcept {
                    alloc::RepairCount const now{alloc::alloc_root_.repairs()};
                    return box.has_runs() && box.state().waits_for_purger(now);
                },
                place);
            count += is_waiting ? 1U : 0U;
        }
        return count;
    }
    // True when a page lies in two runs of the boxes.  Complexity: O(n^2) for the n runs.
    [[nodiscard]] bool has_page_in_two_runs() noexcept {
        core::FixedList<alloc::BoxedRun, alloc::kBoxesOfHeap * alloc::kRunsOfBox> runs{};
        for (alloc::BoxPlace const place : core::IndexRange<alloc::kBoxesOfHeap>{}) {
            with_run_box(
                [&runs](alloc::RunBox const& box) noexcept {
                    for (alloc::BoxedRun const& run : box.runs())
                        static_cast<void>(runs.append(run).expect("the list has a place for each run"));
                },
                place);
        }
        std::size_t meetings = 0;
        for (alloc::BoxedRun const& run : runs) {
            alloc::PageSpan const span = span_of(run);
            for (alloc::BoxedRun const& other : runs)
                meetings += other.meets(span) ? 1U : 0U;
        }
        // Each run meets itself.
        return meetings != runs.size();
    }
    // The pages of a run.
    [[nodiscard]] static alloc::PageSpan span_of(alloc::BoxedRun const& run) noexcept {
        return alloc::PageSpan{.chunk = run.chunk(),
                               .first = run.first(),
                               .last = alloc::ChunkPageIndex::mask(run.first().raw() + run.count() - 1)};
    }
    // Takes the pages of the span out of the boxes, as a take of a block on them does.
    void settle_boxes(alloc::PageSpan const& span) noexcept {
        RawHeap::settle_boxes(::foundation::effects::testing::test(), heap_, span);
    }
    [[nodiscard]] alloc::AddressWord address_of_box(alloc::BoxPlace place) noexcept {
        return RawHeap::address_of_box(::foundation::effects::testing::test(), heap_, place);
    }
    // Plays the purger that starts the call of the first box of the heap, and gives the address of the box.
    [[nodiscard]] alloc::AddressWord start_box_call() noexcept {
        alloc::AddressWord const box = address_of_box(kFirstBox);
        RawHeap::start_box_call(::foundation::effects::testing::test(), box);
        return box;
    }

    // The flush of the outbox at a task boundary.
    static void end_task() noexcept {
        static_cast<void>(alloc::flush_thread_outbox(::foundation::effects::testing::test().alloc));
    }

    // Writes the stamp into the first byte of the block, into its last one, and
    // into the first byte of each page of it, so each of its pages has a frame.
    void write(alloc::SizeClass size_class, alloc::AddressWord block, std::uint8_t stamp) const noexcept {
        with_marked_bytes(size_class, block, [stamp](std::uint8_t& byte) noexcept { byte = stamp; });
    }

    // True when each of those bytes holds the stamp.
    [[nodiscard]] bool holds(alloc::SizeClass size_class, alloc::AddressWord block, std::uint8_t stamp) const noexcept {
        bool is_same = true;
        with_marked_bytes(size_class, block,
                          [stamp, &is_same](std::uint8_t const& byte) noexcept { is_same = is_same && byte == stamp; });
        return is_same;
    }

    // Gives a frame to the page of a block that can be free, as a touch of another part of a larger
    // page of the host does.  The kernel does it and no code writes the page, so a free block keeps
    // its poison.
    void give_frame(alloc::AddressWord block) const noexcept {
        with_chunk_bytes(block, [](::fixy::View<std::uint8_t> bytes, std::uint64_t first) noexcept {
            namespace pages = ::fixy::pages;
            using ::crucible::test::DoorCall;
            pages::PageRange const page =
                pages::storage_of(bytes.window(first, kPageBytes).expect("a page lies in its chunk"));
            pages::populate_pages(test_ctx(), ::crucible::test::door_key_v<DoorCall::madvise>,
                                  ::crucible::test::door_key_v<DoorCall::mincore>, page)
                .expect("the kernel gives a frame to a page of the heap");
        });
    }

private:
    // Calls visit with the bytes of the chunk of the block, and with the place of the block in them.
    // The bytes come from the test door of the source.
    template <class Visit>
    void with_chunk_bytes(alloc::AddressWord block, Visit const& visit) const noexcept {
        alloc::HeapId const self = alloc::heap_of(heap_.self()).expect("a claimed heap has the entry of a heap");
        alloc::OwnedChunk const chunk =
            alloc::OwnedChunk::check(heap_.chunk_map(), block, alloc::AddressWord{window_base()}, self)
                .expect("the heap owns the chunk of its block");
        std::uint64_t const first = offset_of(block) & (alloc::kChunkBytes - 1);
        RootTesting::with_host_source(
            ::foundation::effects::testing::test(), [chunk, first, &visit](alloc::ChunkSource& source) noexcept {
                visit(::fixy::pages::bytes_of_chunk(test_ctx(), source, chunk).expect("an owned chunk is committed"),
                      first);
            });
    }

    // Calls visit with the first byte of the block, its last one, and the first
    // byte of each page of it.
    template <class Visit>
    void with_marked_bytes(alloc::SizeClass size_class, alloc::AddressWord block, Visit const& visit) const noexcept {
        std::uint64_t const slot = alloc::slot_bytes(size_class).raw();
        with_chunk_bytes(block, [slot, &visit](::fixy::View<std::uint8_t> bytes, std::uint64_t first) noexcept {
            std::uint64_t const last = first + slot - 1;
            visit(*bytes.get(first).expect("a block lies in its chunk"));
            for (std::uint64_t at = (first | (kPageBytes - 1)) + 1; at <= last; at += kPageBytes) {
                visit(*bytes.get(at).expect("a block lies in its chunk"));
            }
            visit(*bytes.get(last).expect("a block lies in its chunk"));
        });
    }

    // Three bins of the class, so a round of the slow paths refills and flushes its bin.
    static constexpr std::size_t kSlowPathBlocks = 3 * std::size_t{alloc::bin_capacity(kSlowPathClass)};
    // A count that no round of the slow paths passes.
    static constexpr std::uint64_t kMostRoundPaths = 32;

    alloc::HeapState& heap_;
    core::FixedList<alloc::AddressWord, 2 * kSlowPathBlocks> kept_{};
};

// Runs the body of a case on a second thread, and joins the thread.  Each case has the same type here, so the
// object of this file holds the start of a thread one time and not one time for each case.
void run_on_a_thread(core::CallRef<void() noexcept> const& body, ::fixy::thread::ThreadOptions const& options) {
    ::fixy::BgLoadCtx const bg{::foundation::effects::testing::bg()};
    auto const ended = ::fixy::thread::run_joined_raw_probe(
        bg, test_ctx(), "only the one thread calls the body, and the caller waits for its end", options,
        [&body]() noexcept {
            body();
            return true;
        });
    CRUCIBLE_TEST_ASSERT(test_ctx(), ended.is_ok());
}

// Runs body on a second thread, which has a heap of its own, with notes, and joins
// the thread.  The body holds the asserts.
template <class Body>
void run_with_notes_of(Body const& body, ::fixy::thread::ThreadOptions const& options) {
    auto run = [&body]() noexcept {
        core::Box<Notes> notes = core::mint_box<Notes>(::foundation::effects::testing::test().alloc);
        notes = core::with_mut(std::move(notes), [&body](Notes& held) noexcept {
            TestHeap heap{};
            body(heap, held);
        });
    };
    core::CallRef<void() noexcept> const erased{run};
    run_on_a_thread(erased, options);
}

// The same for a body with no capture, which is a plain function.  So the object of this file holds the notes and
// the heap of all these cases one time.
void run_case_with_notes(void (&body)(TestHeap&, Notes&) noexcept, ::fixy::thread::ThreadOptions const& options) {
    run_with_notes_of(body, options);
}

template <class Body>
[[gnu::always_inline]] inline void run_with_notes(Body const& body, ::fixy::thread::ThreadOptions const& options = {}) {
    if constexpr (requires { *body; }) {
        run_case_with_notes(*body, options);
    } else {
        run_with_notes_of(body, options);
    }
}

// Runs the two bodies one after the other, each on a thread of its own on one CPU.  They share the
// notes, and the second thread adopts the heap of the first one.
template <class First, class Second>
void run_two_owners(First const& first, Second const& second) {
    ::fixy::thread::ThreadOptions const one_cpu = options_on_this_cpu();
    core::Box<Notes> held = core::mint_box<Notes>(::foundation::effects::testing::test().alloc);
    held = core::with_mut(std::move(held), [&one_cpu, &first, &second](Notes& notes) noexcept {
        auto const run_on_one_cpu = [&one_cpu, &notes](auto const& body) noexcept {
            ::fixy::BgLoadCtx const bg{::foundation::effects::testing::bg()};
            static_cast<void>(::fixy::thread::run_joined(bg, one_cpu, [&notes, &body]() noexcept {
                                  TestHeap heap{};
                                  body(heap, notes);
                                  return true;
                              }).expect("the host starts the thread of the test"));
        };
        run_on_one_cpu(first);
        run_on_one_cpu(second);
    });
}

// The stamp of the block of an index: 1 to 251, so no stamp is the zero of a fresh
// page.
[[nodiscard]] std::uint8_t stamp_of(std::size_t index) noexcept {
    return core::wrapping_narrow<std::uint8_t>(index % 251 + 1);
}

// True when each page that a live block uses has a frame, and each page that only
// free blocks used has a frame as free_pages_have_one says.
[[nodiscard]] bool frames_agree(PageUses const& uses, bool free_pages_have_one) noexcept {
    for (std::size_t raw = 0; raw < uses.count; ++raw) {
        ChunkOrdinal const ordinal = ChunkOrdinal::check(raw).expect("an ordinal below the count");
        ChunkFrames const frames{uses.chunks.at(ordinal)};
        core::FixedArray<PageUse, alloc::kPagesPerChunk> const pages = uses.pages.at(ordinal);
        for (alloc::ChunkPageIndex const page : core::IndexRange<alloc::kPagesPerChunk>{}) {
            PageUse const use = pages.at(page);
            if (use.is_used && frames.has_frame(page) != (use.is_live || free_pages_have_one)) return false;
        }
    }
    return true;
}

// The pages with a frame that a block of the test used.  A chunk can hold frames of
// an earlier owner too, and the count leaves them out.
[[nodiscard]] std::size_t count_used_frames(PageUses const& uses) noexcept {
    std::size_t found = 0;
    for (std::size_t raw = 0; raw < uses.count; ++raw) {
        ChunkOrdinal const ordinal = ChunkOrdinal::check(raw).expect("an ordinal below the count");
        ChunkFrames const frames{uses.chunks.at(ordinal)};
        core::FixedArray<PageUse, alloc::kPagesPerChunk> const pages = uses.pages.at(ordinal);
        for (alloc::ChunkPageIndex const page : core::IndexRange<alloc::kPagesPerChunk>{}) {
            if (pages.at(page).is_used && frames.has_frame(page)) ++found;
        }
    }
    return found;
}

// Takes and writes count blocks of the class.  The block k stays live when k is a
// whole count of live_step, and the notes mark the pages of each block.
void take_and_mark(TestHeap& heap, Notes& notes, alloc::SizeClass size_class, std::size_t count,
                   std::size_t live_step) noexcept {
    notes.uses.count = 0;
    std::uint64_t const bytes = alloc::slot_bytes(size_class).raw();
    for (std::size_t index = 0; index < count; ++index) {
        alloc::AddressWord const block = heap.take(size_class);
        heap.write(size_class, block, stamp_of(index));
        notes.blocks.set(block_at(index), block);
        notes.uses.mark(TestHeap::offset_of(block), bytes, index % live_step == 0);
    }
}

// Releases the blocks that take_and_mark did not keep live, or the live ones, and
// gives the blocks of the bins back.
void release_marked(TestHeap& heap, Notes const& notes, alloc::SizeClass size_class, std::size_t count,
                    std::size_t live_step, bool releases_live) noexcept {
    for (std::size_t index = 0; index < count; ++index) {
        if ((index % live_step == 0) == releases_live) heap.release(size_class, notes.blocks.at(block_at(index)));
    }
    heap.flush();
}

[[nodiscard]] bool live_blocks_hold(TestHeap const& heap, Notes const& notes, alloc::SizeClass size_class,
                                    std::size_t count, std::size_t live_step) noexcept {
    for (std::size_t index = 0; index < count; index += live_step) {
        if (!heap.holds(size_class, notes.blocks.at(block_at(index)), stamp_of(index))) return false;
    }
    return true;
}

// Each class: one block of ten stays live, and then none.
void free_pages_of_each_class_go_back(TestRunnerCtx const& test) {
    run_with_notes([](TestHeap& heap, Notes& notes) noexcept {
        TestRunnerCtx const inner = test_ctx();
        constexpr std::size_t kLiveStep = 10;
        for (std::uint32_t value = 1; value <= alloc::kSizeClassCount; ++value) {
            alloc::SizeClass const size_class = class_of(value);
            std::size_t const count = blocks_of(size_class);
            heap.settle();
            take_and_mark(heap, notes, size_class, count, kLiveStep);
            release_marked(heap, notes, size_class, count, kLiveStep, false);
            heap.step();
            CRUCIBLE_TEST_ASSERT(inner, frames_agree(notes.uses, true));
            heap.step();
            TestPurger::purge_each_chunk();
            CRUCIBLE_TEST_ASSERT(inner, frames_agree(notes.uses, false));
            CRUCIBLE_TEST_ASSERT(inner, live_blocks_hold(heap, notes, size_class, count, kLiveStep));
            release_marked(heap, notes, size_class, count, kLiveStep, true);
            heap.step();
            heap.step();
            TestPurger::purge_each_chunk();
            CRUCIBLE_TEST_ASSERT(inner, count_used_frames(notes.uses) == 0);
            static_cast<void>(heap.census());
        }
    });
    pass(test, "  free_pages_of_each_class_go_back: PASSED\n");
}

// The class of 4096 bytes, whose slot is one page.
[[nodiscard]] alloc::SizeClass page_class_of_test() noexcept {
    return alloc::class_for(alloc::Layout::of<core::FixedArray<std::uint8_t, 4096>>()).expect("a page fits a slot");
}

// A class of the small slabs, one of the medium slabs and one of the large runs:
// one for each kind of unit.
[[nodiscard]] core::FixedArray<alloc::SizeClass, 3> class_of_each_kind() noexcept {
    return core::FixedArray<alloc::SizeClass, 3>{page_class_of_test(), class_of(alloc::kLastMediumClass),
                                                 class_of(alloc::kLastMediumClass + 1)};
}

void live_page_between_free_ones_stays(TestRunnerCtx const& test) {
    run_with_notes([](TestHeap& heap, Notes& notes) noexcept {
        TestRunnerCtx const inner = test_ctx();
        constexpr std::size_t kLiveStep = 2;
        alloc::SizeClass const page_class = page_class_of_test();
        std::size_t const count = blocks_of(page_class);
        heap.settle();
        take_and_mark(heap, notes, page_class, count, kLiveStep);
        release_marked(heap, notes, page_class, count, kLiveStep, false);
        for (std::size_t steps = 0; steps < 4; ++steps)
            heap.step();
        CRUCIBLE_TEST_ASSERT(inner, frames_agree(notes.uses, false));
        CRUCIBLE_TEST_ASSERT(inner, live_blocks_hold(heap, notes, page_class, count, kLiveStep));
        release_marked(heap, notes, page_class, count, kLiveStep, true);
    });
    pass(test, "  live_page_between_free_ones_stays: PASSED\n");
}

void take_and_write(TestHeap& heap, Notes& notes, alloc::SizeClass size_class, std::size_t count) noexcept {
    notes.uses.count = 0;
    for (std::size_t index = 0; index < count; ++index) {
        alloc::AddressWord const block = heap.take(size_class);
        heap.write(size_class, block, stamp_of(index));
        notes.blocks.set(block_at(index), block);
        notes.uses.mark(TestHeap::offset_of(block), alloc::slot_bytes(size_class).raw(), false);
    }
}
void release_each(TestHeap& heap, Notes const& notes, alloc::SizeClass size_class, std::size_t count) noexcept {
    for (std::size_t index = 0; index < count; ++index)
        heap.release(size_class, notes.blocks.at(block_at(index)));
    heap.flush();
}
// No block stays live: the live step is more than the count, and the caller
// releases the block 0 with the others.
void take_write_and_release(TestHeap& heap, Notes& notes, alloc::SizeClass size_class, std::size_t count) noexcept {
    take_and_write(heap, notes, size_class, count);
    release_each(heap, notes, size_class, count);
}

void used_page_waits_one_more_step(TestRunnerCtx const& test) {
    run_with_notes([](TestHeap& heap, Notes& notes) noexcept {
        TestRunnerCtx const inner = test_ctx();
        for (alloc::SizeClass const size_class : class_of_each_kind()) {
            heap.settle();
            // The slab of the slow paths goes empty here and not between two rounds,
            // so each round takes the same slab.
            heap.flush();
            take_write_and_release(heap, notes, size_class, kFewestBlocks);
            heap.step();
            // The same blocks again, between the two steps.
            alloc::AddressWord const first = notes.blocks.at(block_at(0));
            take_write_and_release(heap, notes, size_class, kFewestBlocks);
            CRUCIBLE_TEST_ASSERT(inner, notes.blocks.at(block_at(0)) == first);
            heap.step();
            CRUCIBLE_TEST_ASSERT(inner, frames_agree(notes.uses, true));
            heap.step();
            CRUCIBLE_TEST_ASSERT(inner, frames_agree(notes.uses, false));
            // The use of a page that went back gives it a frame, which goes back too.
            take_write_and_release(heap, notes, size_class, kFewestBlocks);
            CRUCIBLE_TEST_ASSERT(inner, notes.blocks.at(block_at(0)) == first);
            CRUCIBLE_TEST_ASSERT(inner, frames_agree(notes.uses, true));
            heap.step();
            heap.step();
            CRUCIBLE_TEST_ASSERT(inner, frames_agree(notes.uses, false));
        }
    });
    pass(test, "  used_page_waits_one_more_step: PASSED\n");
}

// Who gives the blocks of a full slab back.  A bin holds at most a quarter of the
// slots of a slab, so the own thread gives them back in some runs, and the slab is
// partial between them.  An envelope of another thread holds each block of a slab of
// one unit, so the slab goes from full to empty in one run.
enum class WayBack : std::uint8_t {
    own_thread,
    other_thread
};

// Takes and writes each block of one slab, and gives them back.
void fill_and_empty_a_slab(TestHeap& heap, Notes& notes, alloc::SizeClass size_class, WayBack way) noexcept {
    std::size_t const slots = alloc::slab_slots(size_class);
    take_and_mark(heap, notes, size_class, slots, kMostBlocks);
    // The block 0 is no live block here, so its pages count as free ones.
    notes.uses.count = 0;
    for (std::size_t index = 0; index < slots; ++index) {
        std::uint64_t const offset = TestHeap::offset_of(notes.blocks.at(block_at(index)));
        notes.uses.mark(offset, alloc::slot_bytes(size_class).raw(), false);
    }
    CRUCIBLE_TEST_ASSERT(test_ctx(), notes.uses.count == 1);
    if (way == WayBack::own_thread) {
        for (std::size_t index = 0; index < slots; ++index)
            heap.release(size_class, notes.blocks.at(block_at(index)));
    } else {
        ::fixy::BgLoadCtx const bg{::foundation::effects::testing::bg()};
        auto const ended =
            ::fixy::thread::run_joined(bg, ::fixy::thread::ThreadOptions{}, [&notes, size_class, slots]() noexcept {
                TestHeap other{};
                for (std::size_t index = 0; index < slots; ++index)
                    other.release_any(size_class, notes.blocks.at(block_at(index)));
                return true;
            });
        CRUCIBLE_TEST_ASSERT(test_ctx(), ended.is_ok());
    }
    // The flush also gives back the blocks of the envelopes that came in.
    heap.flush();
}

// The same for a slab that goes full between two steps, for each way back.
void full_slab_forgets_its_pages(TestRunnerCtx const& test) {
    run_with_notes([](TestHeap& heap, Notes& notes) noexcept {
        TestRunnerCtx const inner = test_ctx();
        core::FixedArray<alloc::SizeClass, 2> const classes{page_class_of_test(), class_of(alloc::kLastMediumClass)};
        for (alloc::SizeClass const size_class : classes) {
            for (WayBack const way : core::FixedArray<WayBack, 2>{WayBack::own_thread, WayBack::other_thread}) {
                heap.settle();
                heap.flush();
                fill_and_empty_a_slab(heap, notes, size_class, way);
                alloc::AddressWord const first = notes.blocks.at(block_at(0));
                heap.step();
                fill_and_empty_a_slab(heap, notes, size_class, way);
                CRUCIBLE_TEST_ASSERT(inner, notes.blocks.at(block_at(0)) == first);
                heap.step();
                CRUCIBLE_TEST_ASSERT(inner, frames_agree(notes.uses, true));
                heap.step();
                CRUCIBLE_TEST_ASSERT(inner, frames_agree(notes.uses, false));
                fill_and_empty_a_slab(heap, notes, size_class, way);
                CRUCIBLE_TEST_ASSERT(inner, notes.blocks.at(block_at(0)) == first);
                CRUCIBLE_TEST_ASSERT(inner, frames_agree(notes.uses, true));
                heap.step();
                heap.step();
                CRUCIBLE_TEST_ASSERT(inner, frames_agree(notes.uses, false));
            }
        }
    });
    pass(test, "  full_slab_forgets_its_pages: PASSED\n");
}

void refuse_host_decommits() noexcept {
    RootTesting::with_host_source(::foundation::effects::testing::test(), [](alloc::ChunkSource& source) noexcept {
        ::fixy::pages::refuse_decommits(test_ctx(), source);
    });
}
void admit_host_decommits() noexcept {
    RootTesting::with_host_source(::foundation::effects::testing::test(), [](alloc::ChunkSource& source) noexcept {
        ::fixy::pages::admit_decommits(test_ctx(), source);
    });
}

// The heap runs its own steps: one for each flip, at the next tick, and none with
// no flip.  A heap that claimed after a flip starts a step at its first tick, so
// the test lets that step end first.
void tick_steps_one_time_for_each_flip(TestRunnerCtx const& test) {
    run_with_notes([](TestHeap& heap, Notes& notes) noexcept {
        TestRunnerCtx const inner = test_ctx();
        constexpr std::size_t kLiveStep = 2;
        for (alloc::SizeClass const size_class : class_of_each_kind()) {
            heap.run_slow_paths(kStepSlowPaths);
            constexpr std::size_t kCount = 32;
            take_and_mark(heap, notes, size_class, kCount, kLiveStep);
            release_marked(heap, notes, size_class, kCount, kLiveStep, false);
            heap.run_slow_paths(3 * kStepSlowPaths);
            CRUCIBLE_TEST_ASSERT(inner, frames_agree(notes.uses, true));
            TestPurger::flip();
            heap.run_slow_paths(3 * kStepSlowPaths);
            CRUCIBLE_TEST_ASSERT(inner, frames_agree(notes.uses, true));
            TestPurger::flip();
            CRUCIBLE_TEST_ASSERT(inner, frames_agree(notes.uses, true));
            heap.run_slow_paths(kStepSlowPaths);
            CRUCIBLE_TEST_ASSERT(inner, frames_agree(notes.uses, false));
            CRUCIBLE_TEST_ASSERT(inner, live_blocks_hold(heap, notes, size_class, kCount, kLiveStep));
            release_marked(heap, notes, size_class, kCount, kLiveStep, true);
        }
    });
    pass(test, "  tick_steps_one_time_for_each_flip: PASSED\n");
}

// A heap hears of no flip of the source alone.  So each free page keeps its frame through many
// such flips, many ticks and an end of a task, and the next two flips that the heap hears of
// give the pages back.
void flip_of_the_source_alone_starts_no_step(TestRunnerCtx const& test) {
    run_with_notes([](TestHeap& heap, Notes& notes) noexcept {
        TestRunnerCtx const inner = test_ctx();
        for (alloc::SizeClass const size_class : class_of_each_kind()) {
            heap.settle();
            take_write_and_release(heap, notes, size_class, kFewestBlocks);
            for (std::uint32_t flip = 0; flip < 4; ++flip) {
                TestPurger::flip_the_source_alone();
                heap.run_slow_paths(kStepSlowPaths);
                TestHeap::end_task();
            }
            CRUCIBLE_TEST_ASSERT(inner, frames_agree(notes.uses, true));
            TestPurger::flip();
            heap.run_slow_paths(kStepSlowPaths);
            CRUCIBLE_TEST_ASSERT(inner, frames_agree(notes.uses, true));
            TestPurger::flip();
            heap.run_slow_paths(kStepSlowPaths);
            CRUCIBLE_TEST_ASSERT(inner, frames_agree(notes.uses, false));
        }
    });
    pass(test, "  flip_of_the_source_alone_starts_no_step: PASSED\n");
}

// The end of a task starts the step of a new epoch.  The slices of its rest come
// before the next tick, so no tick has a part in it.
void end_of_a_task_starts_a_step(TestRunnerCtx const& test) {
    run_with_notes([](TestHeap& heap, Notes& notes) noexcept {
        TestRunnerCtx const inner = test_ctx();
        for (alloc::SizeClass const size_class : class_of_each_kind()) {
            heap.settle();
            take_write_and_release(heap, notes, size_class, kFewestBlocks);
            TestHeap::end_task();
            TestPurger::flip();
            TestHeap::end_task();
            heap.run_slow_paths(alloc::kHeapTickPeriod / 4);
            CRUCIBLE_TEST_ASSERT(inner, frames_agree(notes.uses, true));
            TestPurger::flip();
            TestHeap::end_task();
            heap.run_slow_paths(alloc::kHeapTickPeriod / 2);
            CRUCIBLE_TEST_ASSERT(inner, frames_agree(notes.uses, false));
        }
    });
    pass(test, "  end_of_a_task_starts_a_step: PASSED\n");
}

// A thread with few slow paths starts the step of each flip at its next one, and with
// no tick.  The slices of the rest come before the tick too.  When a second flip comes in
// the middle of a step, the next step starts after the rest, also with no tick.
void first_slow_path_after_a_flip_starts_a_step(TestRunnerCtx const& test) {
    run_with_notes([](TestHeap& heap, Notes& notes) noexcept {
        TestRunnerCtx const inner = test_ctx();
        for (alloc::SizeClass const size_class : class_of_each_kind()) {
            heap.settle();
            take_write_and_release(heap, notes, size_class, kFewestBlocks);
            TestPurger::flip();
            heap.run_slow_paths(alloc::kHeapTickPeriod / 4);
            CRUCIBLE_TEST_ASSERT(inner, frames_agree(notes.uses, true));
            TestPurger::flip();
            heap.run_slow_paths(alloc::kHeapTickPeriod / 4);
            CRUCIBLE_TEST_ASSERT(inner, frames_agree(notes.uses, false));

            heap.settle();
            take_write_and_release(heap, notes, size_class, kFewestBlocks);
            TestPurger::flip();
            heap.run_slow_paths(1);
            TestPurger::flip();
            heap.run_slow_paths(alloc::kHeapTickPeriod / 2);
            CRUCIBLE_TEST_ASSERT(inner, frames_agree(notes.uses, false));
        }
    });
    pass(test, "  first_slow_path_after_a_flip_starts_a_step: PASSED\n");
}

// True when the kernel takes many runs in one call.  Else each slice gives one run back.
[[nodiscard]] bool has_large_slices() noexcept {
    if (os::has_call_for_ranges()) return true;
    core::report(core::Sink::Err, "[skipped] the host has no call for many ranges\n");
    return false;
}

// Leaves a slow heap with no due page of an earlier case, beside a purger that serves the boxes.
void settle_beside_a_purger(TestHeap& heap) noexcept {
    heap.settle_slow();
    heap.flush();
    heap.step();
    heap.step();
    TestPurger::serve_boxes();
}

// The most pages that one slice gives back, stated here apart from the constant of the heap.  The
// thread waits for the call of a slice, so a larger one stops it for longer.
constexpr std::size_t kMostPagesOfSlice = (std::size_t{16} << 20) / kPageBytes;

// The first slow path after a flip gives the pages of one slice back, and the slices after it give
// the rest.  The free pages of a whole chunk are one run.  The blocks are large, so no tick comes
// while the thread takes and releases them, and the heap keeps each of its empty chunks.
void slice_holds_its_bound_of_pages(TestRunnerCtx const& test) {
    if (!has_large_slices()) return;
    run_with_notes([](TestHeap& heap, Notes& notes) noexcept {
        TestRunnerCtx const inner = test_ctx();
        constexpr std::size_t kBlockBytes = std::size_t{256} << 10;
        constexpr std::size_t kPages = 2 * kMostPagesOfSlice;
        alloc::SizeClass const run_class =
            alloc::class_for(alloc::Layout::of<core::FixedArray<std::uint8_t, kBlockBytes>>())
                .expect("a quarter of a mebibyte fits a run");
        heap.settle_slow();
        std::uint64_t const ticks = heap.count_ticks();
        take_write_and_release(heap, notes, run_class, kPages * kPageBytes / kBlockBytes);
        heap.step();
        CRUCIBLE_TEST_ASSERT(inner, count_used_frames(notes.uses) == kPages);
        CRUCIBLE_TEST_ASSERT(inner, heap.count_empty_chunks() >= kPages / alloc::kPagesPerChunk);
        TestPurger::flip();
        heap.run_one_slow_path();
        // One run of the slice can be a part of the chunk of the small blocks of the slow path.
        std::size_t const given = kPages - count_used_frames(notes.uses);
        CRUCIBLE_TEST_ASSERT(inner, given <= kMostPagesOfSlice);
        CRUCIBLE_TEST_ASSERT(inner, given + alloc::kPagesPerChunk >= kMostPagesOfSlice);
        // Two slices give the rest back, and a third one the chunk that the first one left out.
        for (std::uint64_t path = 0; path < 2 * alloc::kPageSliceGap; ++path)
            heap.run_one_slow_path();
        CRUCIBLE_TEST_ASSERT(inner, count_used_frames(notes.uses) == 0);
        CRUCIBLE_TEST_ASSERT(inner, heap.count_ticks() == ticks);
        heap.release_kept();
    });
    pass(test, "  slice_holds_its_bound_of_pages: PASSED\n");
}

// Each second page stays live, so each free page is a run of its own.  A flip comes before each slow
// path, and the slow path gives back the runs of one slice and no more.  The slow paths of the case
// have each place in the gap of the slices, so in one of them a slice of the rest is due too.
void slow_path_runs_one_slice(TestRunnerCtx const& test) {
    if (!has_large_slices()) return;
    run_with_notes([](TestHeap& heap, Notes& notes) noexcept {
        TestRunnerCtx const inner = test_ctx();
        constexpr std::size_t kLiveStep = 2;
        constexpr std::size_t kSlices = 1 + std::size_t{alloc::kPageSliceGap};
        constexpr std::size_t kCount = (kSlices + 1) * alloc::kPageSlice.runs * kLiveStep;
        alloc::SizeClass const page_class = page_class_of_test();
        heap.settle_slow();
        take_and_mark(heap, notes, page_class, kCount, kLiveStep);
        release_marked(heap, notes, page_class, kCount, kLiveStep, false);
        heap.step();
        // The first slice can also have the runs of the chunk of the small blocks.
        TestPurger::flip();
        heap.run_one_slow_path();
        std::size_t before = count_used_frames(notes.uses);
        for (std::uint64_t path = 0; path < alloc::kPageSliceGap; ++path) {
            TestPurger::flip();
            heap.run_one_slow_path();
            std::size_t const left = count_used_frames(notes.uses);
            CRUCIBLE_TEST_ASSERT(inner, before - left == alloc::kPageSlice.runs);
            before = left;
        }
        CRUCIBLE_TEST_ASSERT(inner, live_blocks_hold(heap, notes, page_class, kCount, kLiveStep));
        heap.release_kept();
        release_marked(heap, notes, page_class, kCount, kLiveStep, true);
    });
    pass(test, "  slow_path_runs_one_slice: PASSED\n");
}

// The places of the free pages of a case, each one a run of its own.
enum class RunPlaces : std::uint8_t {
    // Three slices of a heap that makes its own calls.
    each_second_page,
    one_page_of_each_chunk,
    // The same as each_second_page, with as many runs as one box takes, as the boxes of a heap take, and more.
    runs_of_one_box,
    runs_of_the_boxes,
    more_than_the_boxes,
    // The same, with 64 slices of a heap that makes its own calls.
    each_second_page_of_32_mib,
};

// The blocks of a case with free pages at these places.
[[nodiscard]] constexpr std::size_t count_blocks_of(RunPlaces places) noexcept {
    switch (places) {
        case RunPlaces::one_page_of_each_chunk:
            return 5 * alloc::kPagesPerChunk;
        case RunPlaces::runs_of_one_box:
            return 2 * alloc::kRunsOfBox;
        case RunPlaces::runs_of_the_boxes:
            return 2 * alloc::kBoxesOfHeap * alloc::kRunsOfBox;
        case RunPlaces::more_than_the_boxes:
            return 2 * (alloc::kBoxesOfHeap + 3) * alloc::kRunsOfBox;
        case RunPlaces::each_second_page_of_32_mib:
            return kMostBlocks;
        case RunPlaces::each_second_page:
        default:
            return 6 * alloc::kPageSlice.runs;
    }
}

// Blocks of one page each, of which some went back and are free runs.  The stamp of a free block is zero.
class PageRuns final {
public:
    PageRuns(TestHeap& heap, Notes& notes, RunPlaces places) noexcept
        : heap_{heap}, notes_{notes}, count_{count_blocks_of(places)} {
        notes.uses.count = 0;
        for (std::size_t index = 0; index < count_; ++index) {
            alloc::AddressWord const block = heap.take(page_class_of_test());
            std::uint64_t const offset = TestHeap::offset_of(block);
            std::size_t const chunks = notes.uses.count;
            static_cast<void>(notes.uses.ordinal_of(offset >> alloc::kChunkShift));
            bool const is_free =
                places == RunPlaces::one_page_of_each_chunk ? notes.uses.count != chunks : index % 2 != 0;
            std::uint8_t const stamp = is_free ? std::uint8_t{0} : stamp_of(index);
            heap.write(page_class_of_test(), block, stamp);
            notes.blocks.set(block_at(index), block);
            notes.stamps.set(block_at(index), stamp);
            notes.uses.mark(offset, kPageBytes, !is_free);
        }
        notes.taken = count_;
        release_(true);
    }
    // The runs that an earlier owner of the heap made with the notes.
    PageRuns(TestHeap& heap, Notes& notes) noexcept : heap_{heap}, notes_{notes}, count_{notes.taken} {}

    // Requires the bytes of each live block, and gives them back.
    void end() noexcept {
        for (std::size_t index = 0; index < count_; ++index) {
            std::uint8_t const stamp = notes_.stamps.at(block_at(index));
            bool const holds =
                stamp == 0 || heap_.holds(page_class_of_test(), notes_.blocks.at(block_at(index)), stamp);
            CRUCIBLE_TEST_ASSERT(test_ctx(), holds);
        }
        release_(false);
    }

    [[nodiscard]] bool has_each_frame() const noexcept { return frames_agree(notes_.uses, true); }

    // The free runs that still have their frame.
    [[nodiscard]] std::size_t count_left() const noexcept {
        std::size_t live = 0;
        for (std::size_t index = 0; index < count_; ++index)
            live += notes_.stamps.at(block_at(index)) != 0 ? 1U : 0U;
        return count_used_frames(notes_.uses) - live;
    }

    // The most of these runs that the end of a task and each slow path after it give back, over enough
    // slow paths for some slices.
    [[nodiscard]] std::size_t most_of_a_slice() noexcept {
        std::size_t before = count_used_frames(notes_.uses);
        TestHeap::end_task();
        std::size_t most = before - count_used_frames(notes_.uses);
        before -= most;
        for (std::uint64_t path = 0; path < 16 * alloc::kPageSliceGap; ++path) {
            heap_.run_flushed_slow_path();
            std::size_t const left = count_used_frames(notes_.uses);
            most = core::max(most, before - left);
            before = left;
        }
        return most;
    }

private:
    void release_(bool frees) noexcept {
        for (std::size_t index = 0; index < count_; ++index) {
            if ((notes_.stamps.at(block_at(index)) == 0) == frees)
                heap_.release(page_class_of_test(), notes_.blocks.at(block_at(index)));
        }
        heap_.flush();
    }

    TestHeap& heap_;
    Notes& notes_;
    std::size_t count_;
};

// The count of the slow paths between two looks that find a flip decides the size of the slices.  A
// slice of a busy heap has fewer runs, and it walks one chunk.
void busy_heap_runs_smaller_slices(TestRunnerCtx const& test) {
    if (!has_large_slices()) return;
    static_assert(alloc::kBusyPageSlice.runs < alloc::kPageSlice.runs);
    run_with_notes([](TestHeap& heap, Notes& notes) noexcept {
        TestRunnerCtx const inner = test_ctx();
        for (RunPlaces const places :
             core::FixedArray<RunPlaces, 2>{RunPlaces::each_second_page, RunPlaces::one_page_of_each_chunk}) {
            for (bool const is_busy : core::FixedArray<bool, 2>{false, true}) {
                heap.settle();
                PageRuns runs{heap, notes, places};
                TestPurger::flip();
                std::uint64_t const look = heap.count_slow_paths();
                heap.run_to_slow_path(look + alloc::kBusyHeapPaths - (is_busy ? 0U : 1U));
                CRUCIBLE_TEST_ASSERT(inner, runs.has_each_frame());
                std::size_t const of_busy = places == RunPlaces::each_second_page ? alloc::kBusyPageSlice.runs : 1;
                std::size_t const of_slow =
                    places == RunPlaces::each_second_page ? alloc::kPageSlice.runs : notes.uses.count;
                TestPurger::flip();
                CRUCIBLE_TEST_ASSERT(inner, runs.most_of_a_slice() == (is_busy ? of_busy : of_slow));
                runs.end();
            }
        }
    });
    pass(test, "  busy_heap_runs_smaller_slices: PASSED\n");
}

// A thread knows no such count before its second look, and its slices are the small ones.  The first
// thread leaves a heap that saw each flip, so the first look of the next one is after its flip.  The last
// look of the first thread is at a low count, and the next thread does not take that count for its own.
void first_look_of_a_thread_runs_a_small_slice(TestRunnerCtx const& test) {
    if (!has_large_slices()) return;
    ::fixy::thread::ThreadOptions const one_cpu = options_on_this_cpu();
    run_with_notes([](TestHeap& heap, Notes&) noexcept { heap.settle_slow(); }, one_cpu);
    run_with_notes(
        [](TestHeap& heap, Notes& notes) noexcept {
            PageRuns runs{heap, notes, RunPlaces::each_second_page};
            heap.step();
            TestPurger::flip();
            CRUCIBLE_TEST_ASSERT(test_ctx(), runs.most_of_a_slice() == alloc::kBusyPageSlice.runs);
            runs.end();
        },
        one_cpu);
    pass(test, "  first_look_of_a_thread_runs_a_small_slice: PASSED\n");
}

// No take waits for the slice at the end of a thread, so it is a large one, also for a thread whose heap
// counts as busy.
void end_of_a_thread_runs_a_large_slice(TestRunnerCtx const& test) {
    if (!has_large_slices()) return;
    core::Atomic<std::size_t> made{0};
    run_two_owners(
        [&made](TestHeap& heap, Notes& notes) noexcept {
            heap.settle();
            PageRuns const runs{heap, notes, RunPlaces::each_second_page};
            heap.step();
            made.store_release(runs.count_left());
            TestPurger::flip();
        },
        [&made](TestHeap& heap, Notes& notes) noexcept {
            PageRuns runs{heap, notes};
            CRUCIBLE_TEST_ASSERT(test_ctx(), made.load_acquire() - runs.count_left() > alloc::kBusyPageSlice.runs);
            runs.end();
        });
    pass(test, "  end_of_a_thread_runs_a_large_slice: PASSED\n");
}

// A filter refuses the call for many ranges.  The first slice learns that.  Each later slice of a slow
// heap gives back fewer runs, and one of a busy heap gives back one.  The process keeps the fact, and a
// thread with no filter finds the call again.  This case is the last one of the test.
void slices_with_no_call_for_ranges_have_few_runs(TestRunnerCtx const& test) {
    if (!has_large_slices()) return;
    run_with_notes([](TestHeap& heap, Notes& notes) noexcept {
        TestRunnerCtx const inner = test_ctx();
        heap.settle_slow();
        PageRuns runs{heap, notes, RunPlaces::each_second_page};
        heap.step();
        bool const is_filtered =
            ::crucible::test::filter_call({.call = ::crucible::test::FilteredSyscall::process_madvise,
                                           .mask = 0,
                                           .error = ::fixy::some(os::Errno::eperm)});
        if (!is_filtered) {
            core::report(core::Sink::Err, "[skipped] the host refuses a filter of the system calls of a thread\n");
            runs.end();
            return;
        }
        TestPurger::flip();
        for (std::uint64_t path = 0; path <= 4 * alloc::kPageSliceGap && os::has_call_for_ranges(); ++path)
            heap.run_flushed_slow_path();
        CRUCIBLE_TEST_ASSERT(inner, !os::has_call_for_ranges());
        CRUCIBLE_TEST_ASSERT(inner, runs.most_of_a_slice() == alloc::kSplitPageSlice.runs);
        runs.end();
        PageRuns of_busy{heap, notes, RunPlaces::each_second_page};
        heap.step();
        heap.run_to_slow_path(heap.count_slow_paths() + alloc::kBusyHeapPaths);
        TestPurger::flip();
        CRUCIBLE_TEST_ASSERT(inner, of_busy.most_of_a_slice() == 1);
        of_busy.end();
    });
    run_with_notes([](TestHeap& heap, Notes& notes) noexcept {
        heap.settle_slow();
        bool const has_call = os::has_call_for_ranges();
        os::ask_again_for_ranges();
        CRUCIBLE_TEST_ASSERT(test_ctx(), os::has_call_for_ranges() == has_call);
        PageRuns runs{heap, notes, RunPlaces::each_second_page};
        heap.step();
        heap.step();
        CRUCIBLE_TEST_ASSERT(test_ctx(), os::has_call_for_ranges() && runs.count_left() == 0);
        runs.end();
    });
    pass(test, "  slices_with_no_call_for_ranges_have_few_runs: PASSED\n");
}

// A block of one page that stays live after its thread, and the free ones behind it.
struct PagesOfAnEndedThread final {
    static constexpr std::size_t kPages = 8;

    alloc::ChunkOwner owner = alloc::ChunkOwner::none;
    core::FixedArray<alloc::AddressWord, kPages> blocks{};

    // The pages with a frame behind the live block.
    [[nodiscard]] std::size_t count_free_frames() const noexcept {
        ChunkFrames const frames{TestHeap::offset_of(blocks.at(core::index<0>())) >> alloc::kChunkShift};
        std::size_t found = 0;
        for (core::Index<kPages> const index : core::IndexRange<kPages>{}) {
            std::uint64_t const page = TestHeap::offset_of(blocks.at(index)) >> alloc::kPageShift;
            if (index.raw() != 0 && frames.has_frame(alloc::ChunkPageIndex::mask(page))) ++found;
        }
        return found;
    }
};

// Threads on one CPU hold one heap, one after the other, and each one ends before its
// first tick.  The heap holds a live block, so its chunk stays with it.  The end of
// each thread runs one slice of the page step, so the free pages beside the block go
// back at the second step, with no tick and no flush at the end of a task.
void short_threads_give_the_free_pages_back(TestRunnerCtx const& test) {
    ::foundation::algebra::lattices::AffinityMask const one_cpu =
        ::foundation::algebra::lattices::mask_of_cpu(
            ::fixy::sched::read_current_cpu(test).expect("the kernel gives the CPU of this thread"))
            .expect("the CPU of this thread has a mask");
    auto const run_on_one_cpu = [one_cpu](auto body) noexcept {
        ::fixy::BgLoadCtx const bg{::foundation::effects::testing::bg()};
        auto const values =
            ::fixy::thread::run_joined(bg, ::fixy::thread::ThreadOptions{.affinity = one_cpu}, std::move(body))
                .expect("the host starts the thread of the test");
        return values.at(::fixy::index<0>());
    };
    PagesOfAnEndedThread const ended = run_on_one_cpu([] noexcept {
        TestHeap heap{};
        heap.settle();
        heap.flush();
        PagesOfAnEndedThread pages{.owner = alloc::current_heap().self()};
        alloc::SizeClass const page_class = page_class_of_test();
        for (core::Index<PagesOfAnEndedThread::kPages> const index : core::IndexRange<PagesOfAnEndedThread::kPages>{}) {
            pages.blocks.set(index, heap.take(page_class));
            heap.write(page_class, pages.blocks.at(index), stamp_of(index.raw()));
        }
        for (core::Index<PagesOfAnEndedThread::kPages> const index : core::IndexRange<PagesOfAnEndedThread::kPages>{}) {
            if (index.raw() != 0) heap.release(page_class, pages.blocks.at(index));
        }
        return pages;
    });
    CRUCIBLE_TEST_ASSERT(test, ended.count_free_frames() == PagesOfAnEndedThread::kPages - 1);
    // Each thread runs one slice, so some threads run a whole step of the small heap.
    constexpr std::size_t kThreads = 40;
    auto const run_short_threads = [&test, &run_on_one_cpu, &ended] noexcept {
        for (std::size_t index = 0; index < kThreads; ++index) {
            alloc::ChunkOwner const owner = run_on_one_cpu([] noexcept {
                static_cast<void>(TestHeap{});
                return alloc::current_heap().self();
            });
            CRUCIBLE_TEST_ASSERT(test, owner == ended.owner);
        }
    };
    run_short_threads();
    CRUCIBLE_TEST_ASSERT(test, ended.count_free_frames() == PagesOfAnEndedThread::kPages - 1);
    TestPurger::flip();
    run_short_threads();
    CRUCIBLE_TEST_ASSERT(test, ended.count_free_frames() == PagesOfAnEndedThread::kPages - 1);
    TestPurger::flip();
    run_short_threads();
    CRUCIBLE_TEST_ASSERT(test, ended.count_free_frames() == 0);
    bool const holds_its_bytes = run_on_one_cpu([ended] noexcept {
        TestHeap heap{};
        alloc::AddressWord const live = ended.blocks.at(core::index<0>());
        bool const is_same = heap.holds(page_class_of_test(), live, stamp_of(0));
        heap.release(page_class_of_test(), live);
        return is_same;
    });
    CRUCIBLE_TEST_ASSERT(test, holds_its_bytes);
    pass(test, "  short_threads_give_the_free_pages_back: PASSED\n");
}

// The bound of a slice that gives back at most one run.
constexpr alloc::PageSliceBound kOneRun{.map_entries = 64, .chunks = 1, .runs = 1, .pages = alloc::kPagesPerChunk};

// The slices of one step from its start to its end, each with at most one run.
[[nodiscard]] std::size_t count_slices(TestHeap& heap) noexcept {
    std::size_t slices = 0;
    alloc::PageCursor cursor{};
    do {
        cursor = heap.step_slice(cursor, kOneRun);
        ++slices;
    } while (cursor.has_rest());
    return slices;
}

// Six runs of five units fill the units 0 to 29 of a chunk, and the release of each
// second one leaves three free runs in the units.  In a process whose first block this
// is, the chunk is the chunk 0, so the first two slices stop in the first chunk, and the
// step goes on from there.
void rest_in_the_first_chunk_goes_on(TestRunnerCtx const& test) {
    run_with_notes([](TestHeap& heap, Notes& notes) noexcept {
        TestRunnerCtx const inner = test_ctx();
        constexpr std::size_t kRuns = 6;
        constexpr std::size_t kLiveStep = 2;
        alloc::SizeClass const run_class = class_of(alloc::kLastMediumClass + 1);
        CRUCIBLE_TEST_ASSERT(inner, alloc::large_run_units(run_class) == 5);
        take_and_mark(heap, notes, run_class, kRuns, kLiveStep);
        release_marked(heap, notes, run_class, kRuns, kLiveStep, false);
        heap.step();
        CRUCIBLE_TEST_ASSERT(inner, frames_agree(notes.uses, true));
        CRUCIBLE_TEST_ASSERT(inner, count_slices(heap) >= kRuns / kLiveStep);
        CRUCIBLE_TEST_ASSERT(inner, frames_agree(notes.uses, false));
        CRUCIBLE_TEST_ASSERT(inner, live_blocks_hold(heap, notes, run_class, kRuns, kLiveStep));
        release_marked(heap, notes, run_class, kRuns, kLiveStep, true);
    });
    pass(test, "  rest_in_the_first_chunk_goes_on: PASSED\n");
}

void refused_page_goes_back_later(TestRunnerCtx const& test) {
    run_with_notes([](TestHeap& heap, Notes& notes) noexcept {
        TestRunnerCtx const inner = test_ctx();
        for (alloc::SizeClass const size_class : class_of_each_kind()) {
            heap.settle();
            take_write_and_release(heap, notes, size_class, kFewestBlocks);
            heap.step();
            refuse_host_decommits();
            heap.step();
            CRUCIBLE_TEST_ASSERT(inner, frames_agree(notes.uses, true));
            // Slices of one run each go on past a refused run, so the step ends.
            CRUCIBLE_TEST_ASSERT(inner, count_slices(heap) != 0);
            CRUCIBLE_TEST_ASSERT(inner, frames_agree(notes.uses, true));
            admit_host_decommits();
            heap.step();
            CRUCIBLE_TEST_ASSERT(inner, frames_agree(notes.uses, false));
        }
    });
    pass(test, "  refused_page_goes_back_later: PASSED\n");
}

// Each second block of a chunk stays live, so a step finds more runs in it than one list holds.  The
// kernel answers a full list in the middle of the chunk, and it refuses each run.  A refused page waits
// one step more, so the next step gives none of these pages back.  Only the unit of the run that finds
// the list full gets its aged pages behind the answer, so its pages can go back one step earlier.
void refused_list_in_a_chunk_waits_one_step_more(TestRunnerCtx const& test) {
    run_with_notes([](TestHeap& heap, Notes& notes) noexcept {
        TestRunnerCtx const inner = test_ctx();
        constexpr std::size_t kLiveStep = 2;
        core::FixedArray<alloc::SizeClass, 2> const classes{page_class_of_test(),
                                                            class_of(std::uint32_t{alloc::kLastSmallClass} + 1)};
        for (alloc::SizeClass const size_class : classes) {
            std::size_t const count = alloc::kChunkBytes / alloc::slot_bytes(size_class).raw();
            std::size_t const lists = count / kLiveStep / alloc::kMaxFreeRuns;
            CRUCIBLE_TEST_ASSERT(inner, lists != 0);
            heap.settle();
            take_and_mark(heap, notes, size_class, count, kLiveStep);
            release_marked(heap, notes, size_class, count, kLiveStep, false);
            heap.step();
            refuse_host_decommits();
            heap.step();
            admit_host_decommits();
            CRUCIBLE_TEST_ASSERT(inner, frames_agree(notes.uses, true));
            std::size_t const before = count_used_frames(notes.uses);
            heap.step();
            CRUCIBLE_TEST_ASSERT(inner, before - count_used_frames(notes.uses) <= lists * alloc::kPagesPerUnit);
            heap.step();
            CRUCIBLE_TEST_ASSERT(inner, frames_agree(notes.uses, false));
            CRUCIBLE_TEST_ASSERT(inner, live_blocks_hold(heap, notes, size_class, count, kLiveStep));
            release_marked(heap, notes, size_class, count, kLiveStep, true);
        }
    });
    pass(test, "  refused_list_in_a_chunk_waits_one_step_more: PASSED\n");
}

// The pages of the next case.  Of each eight pages, the page 1 is a free run of its own, and the pages
// 3 and 4 and the pages 6 and 7 are free runs of two.  The others stay live.
struct RunsOfTwoSizes final {
    static constexpr std::size_t kBlocks = 64;

    [[nodiscard]] static std::uint64_t place_of(alloc::AddressWord block) noexcept {
        return (TestHeap::offset_of(block) >> alloc::kPageShift) % 8;
    }
    [[nodiscard]] static bool is_live(alloc::AddressWord block) noexcept {
        std::uint64_t const place = place_of(block);
        return place == 0 || place == 2 || place == 5;
    }
    [[nodiscard]] static bool is_alone(alloc::AddressWord block) noexcept { return place_of(block) == 1; }
    [[nodiscard]] static bool has_frame(alloc::AddressWord block) noexcept {
        std::uint64_t const page = TestHeap::offset_of(block) >> alloc::kPageShift;
        return ChunkFrames{page / alloc::kPagesPerChunk}.has_frame(alloc::ChunkPageIndex::mask(page));
    }

    template <class Visit>
    static void visit_blocks(Notes const& notes, Visit const& visit) noexcept {
        for (std::size_t index = 0; index < kBlocks; ++index)
            visit(index, notes.blocks.at(block_at(index)));
    }
};

// The kernel refuses each free run of one page in a list, and it takes the other runs.  The thread with
// the filter ends then, and the next one adopts its heap.  Two later steps give the refused pages back.
// They ask for no page that went back, so a new frame of such a page stays.  The first owner makes the
// call, or it plays the purger that serves its box.
void refused_run_of_a_list_goes_back_later(TestRunnerCtx const& test, PageReturn way) {
    using Runs = RunsOfTwoSizes;
    if (way == PageReturn::by_purger && !has_large_slices()) return;
    core::Atomic<std::uint32_t> has_filter{0};
    run_two_owners(
        [&has_filter, way](TestHeap& heap, Notes& own) noexcept {
            alloc::SizeClass const page_class = page_class_of_test();
            if (way == PageReturn::by_purger) {
                settle_beside_a_purger(heap);
            } else {
                heap.settle();
            }
            for (std::size_t index = 0; index < Runs::kBlocks; ++index) {
                own.blocks.set(block_at(index), heap.take(page_class));
                heap.write(page_class, own.blocks.at(block_at(index)), stamp_of(index));
            }
            Runs::visit_blocks(own, [&heap, page_class](std::size_t, alloc::AddressWord block) noexcept {
                if (!Runs::is_live(block)) heap.release(page_class, block);
            });
            heap.flush();
            heap.step();
            if (!::crucible::test::refuse_ranges_of(kPageBytes)) return;
            has_filter.store_release(1);
            if (way == PageReturn::by_purger) {
                TestPurger::flip();
                TestHeap::end_task();
                CRUCIBLE_TEST_ASSERT(test_ctx(), heap.has_open_box());
                TestPurger::serve_boxes();
            } else {
                heap.step();
            }
            Runs::visit_blocks(own, [](std::size_t, alloc::AddressWord block) noexcept {
                bool const stays = Runs::is_live(block) || Runs::is_alone(block);
                CRUCIBLE_TEST_ASSERT(test_ctx(), Runs::has_frame(block) == stays);
            });
        },
        [&has_filter](TestHeap& heap, Notes& own) noexcept {
            alloc::SizeClass const page_class = page_class_of_test();
            Runs::visit_blocks(own, [&heap](std::size_t, alloc::AddressWord block) noexcept {
                if (!Runs::is_live(block) && !Runs::is_alone(block)) heap.give_frame(block);
            });
            heap.step();
            heap.step();
            bool const is_filtered = has_filter.load_acquire() != 0;
            auto const look = [&heap, page_class, is_filtered](std::size_t index, alloc::AddressWord block) noexcept {
                TestRunnerCtx const inner = test_ctx();
                CRUCIBLE_TEST_ASSERT(inner, !is_filtered || Runs::has_frame(block) != Runs::is_alone(block));
                if (!Runs::is_live(block)) return;
                CRUCIBLE_TEST_ASSERT(inner, heap.holds(page_class, block, stamp_of(index)));
                heap.release(page_class, block);
            };
            Runs::visit_blocks(own, look);
            TestPurger::close_boxes();
        });
    if (has_filter.load_acquire() == 0) {
        core::report(core::Sink::Err, "[skipped] the host refuses a filter of the system calls of a thread\n");
        return;
    }
    pass(test, "  refused_run_of_a_{}_goes_back_later: PASSED\n",
         way == PageReturn::by_purger ? core::TextView{"box"} : core::TextView{"list"});
}

// Each second page of the class of one page is a free run of its own.
void slices_of_a_step_give_one_run_each(TestRunnerCtx const& test) {
    run_with_notes([](TestHeap& heap, Notes& notes) noexcept {
        TestRunnerCtx const inner = test_ctx();
        constexpr std::size_t kLiveStep = 2;
        alloc::SizeClass const page_class = page_class_of_test();
        std::size_t const count = blocks_of(page_class);
        heap.settle();
        take_and_mark(heap, notes, page_class, count, kLiveStep);
        release_marked(heap, notes, page_class, count, kLiveStep, false);
        heap.step();
        std::size_t frames = count_used_frames(notes.uses);
        std::size_t slices = 0;
        alloc::PageCursor cursor{};
        do {
            cursor = heap.step_slice(cursor, kOneRun);
            ++slices;
            std::size_t const left = count_used_frames(notes.uses);
            CRUCIBLE_TEST_ASSERT(inner, left <= frames && frames - left <= 1);
            frames = left;
        } while (cursor.has_rest());
        CRUCIBLE_TEST_ASSERT(inner, slices >= count / kLiveStep);
        CRUCIBLE_TEST_ASSERT(inner, frames_agree(notes.uses, false));
        CRUCIBLE_TEST_ASSERT(inner, live_blocks_hold(heap, notes, page_class, count, kLiveStep));
        release_marked(heap, notes, page_class, count, kLiveStep, true);
    });
    pass(test, "  slices_of_a_step_give_one_run_each: PASSED\n");
}

// The first chunk full of live blocks of one page each, among the blocks that the notes hold.  A case
// gives single pages of it back.  A later chunk of the blocks stands behind it.
class FullChunk final {
public:
    FullChunk(TestHeap& heap, Notes& notes) noexcept : heap_{heap}, notes_{notes} {
        take_and_mark(heap, notes, page_class_of_test(), kBlocks, 1);
        for (ChunkOrdinal const ordinal : core::IndexRange<kMostChunks>{}) {
            if (ordinal.raw() >= notes.uses.count || !is_full_(ordinal)) continue;
            chunk_ = core::min(chunk_, notes.uses.chunks.at(ordinal));
        }
        CRUCIBLE_TEST_ASSERT(test_ctx(), chunk_ != kNoChunk);
        heap.settle();
        heap.step();
        heap.step();
    }

    // Gives the pages from first up to end back, each step-th one.
    void release(std::size_t first, std::size_t end, std::size_t step = 1) noexcept {
        for (std::size_t page = first; page < end; page += step) {
            heap_.release(page_class_of_test(), block_of(page));
            released_.set(alloc::ChunkPageIndex::mask(page), true);
        }
        heap_.flush();
    }

    // The pages from first up to end that have a frame, each step-th one.
    [[nodiscard]] std::size_t count_frames(std::size_t first, std::size_t end, std::size_t step = 1) const noexcept {
        ChunkFrames const frames{chunk_};
        std::size_t found = 0;
        for (std::size_t page = first; page < end; page += step)
            found += std::size_t{frames.has_frame(alloc::ChunkPageIndex::mask(page))};
        return found;
    }

    // Takes a block of one page, writes it, and gives it back.  The block lies in the pages from first
    // up to end, which the case gave back.
    void use_one_of(std::size_t first, std::size_t end) noexcept {
        alloc::AddressWord const block = heap_.take(page_class_of_test());
        std::uint64_t const offset = TestHeap::offset_of(block);
        std::size_t const page = alloc::ChunkPageIndex::mask(offset >> alloc::kPageShift).raw();
        CRUCIBLE_TEST_ASSERT(test_ctx(), offset >> alloc::kChunkShift == chunk_ && page >= first && page < end);
        heap_.write(page_class_of_test(), block, stamp_of(page));
        heap_.release(page_class_of_test(), block);
        heap_.flush();
    }
    // The kernel gives a frame to a page, and no code writes it.
    void give_frame(std::size_t page) noexcept { heap_.give_frame(block_of(page)); }

    // Gives each other block back.
    void release_rest() noexcept {
        for (std::size_t index = 0; index < kBlocks; ++index) {
            alloc::AddressWord const block = notes_.blocks.at(block_at(index));
            std::uint64_t const offset = TestHeap::offset_of(block);
            bool const is_released = offset >> alloc::kChunkShift == chunk_
                                  && released_.at(alloc::ChunkPageIndex::mask(offset >> alloc::kPageShift));
            if (!is_released) heap_.release(page_class_of_test(), block);
        }
        heap_.flush();
    }

private:
    // The blocks of four chunks, so one chunk of them is full.
    static constexpr std::size_t kBlocks = 4 * std::size_t{alloc::kPagesPerChunk};
    static constexpr std::uint64_t kNoChunk = ~std::uint64_t{0};

    [[nodiscard]] bool is_full_(ChunkOrdinal ordinal) const noexcept {
        for (PageUse const use : notes_.uses.pages.at(ordinal))
            if (!use.is_used) return false;
        return true;
    }
    [[nodiscard]] alloc::AddressWord block_of(std::size_t page) const noexcept {
        return alloc::AddressWord{window_base() + (chunk_ << alloc::kChunkShift)
                                  + (std::uint64_t{page} << alloc::kPageShift)};
    }

    TestHeap& heap_;
    Notes& notes_;
    std::uint64_t chunk_ = kNoChunk;
    core::FixedArray<bool, alloc::kPagesPerChunk> released_{};
};

// The slices of one step stop at a run in the middle of a chunk.  A page that is free for its first
// step keeps its frame in this step, also when it lies before the stop or in the unit of the run that
// waits, and the next step gives it back.
void stop_in_a_chunk_keeps_a_fresh_page(TestRunnerCtx const& test) {
    struct Pages final {
        std::size_t first = 0;
        std::size_t waiting = 0;
        std::size_t fresh = 0;
    };
    run_with_notes([](TestHeap& heap, Notes& notes) noexcept {
        TestRunnerCtx const inner = test_ctx();
        FullChunk chunk{heap, notes};
        core::FixedArray<Pages, 2> const cases{Pages{.first = 160, .waiting = 320, .fresh = 5},
                                               Pages{.first = 176, .waiting = 352, .fresh = 354}};
        for (Pages const pages : cases) {
            chunk.release(pages.first, pages.first + 1);
            chunk.release(pages.waiting, pages.waiting + 1);
            heap.step();
            chunk.release(pages.fresh, pages.fresh + 1);
            CRUCIBLE_TEST_ASSERT(inner, count_slices(heap) >= 2);
            CRUCIBLE_TEST_ASSERT(inner, chunk.count_frames(pages.first, pages.first + 1) == 0);
            CRUCIBLE_TEST_ASSERT(inner, chunk.count_frames(pages.waiting, pages.waiting + 1) == 0);
            CRUCIBLE_TEST_ASSERT(inner, chunk.count_frames(pages.fresh, pages.fresh + 1) == 1);
            heap.step();
            CRUCIBLE_TEST_ASSERT(inner, chunk.count_frames(pages.fresh, pages.fresh + 1) == 0);
        }
        chunk.release_rest();
    });
    pass(test, "  stop_in_a_chunk_keeps_a_fresh_page: PASSED\n");
}

// A flip comes while the step of the flip before it has a rest of many runs.  The rest goes on, and
// the next step starts after it with no tick: it gives a page back that was free for its first step in
// the step before.
void flip_inside_a_step_starts_the_next_one(TestRunnerCtx const& test) {
    run_with_notes([](TestHeap& heap, Notes& notes) noexcept {
        TestRunnerCtx const inner = test_ctx();
        // A slow path runs one slice, and the runs are those of two.
        constexpr std::size_t kEnd = 4 * std::size_t{alloc::kPageSlice.runs};
        constexpr std::size_t kLate = kEnd + 100;
        static_assert(kLate < alloc::kPagesPerChunk);
        FullChunk chunk{heap, notes};
        heap.settle();
        std::uint64_t const ticks = heap.count_ticks();
        chunk.release(0, kEnd, 2);
        TestPurger::flip();
        heap.run_slow_paths(alloc::kHeapTickPeriod / 8);
        chunk.release(kLate, kLate + 1);
        TestPurger::flip();
        heap.run_one_slow_path();
        CRUCIBLE_TEST_ASSERT(inner, chunk.count_frames(0, kEnd, 2) != 0);
        CRUCIBLE_TEST_ASSERT(inner, chunk.count_frames(0, kEnd, 2) < kEnd / 2);
        TestPurger::flip();
        heap.run_slow_paths(alloc::kHeapTickPeriod / 2);
        CRUCIBLE_TEST_ASSERT(inner, heap.count_ticks() == ticks);
        CRUCIBLE_TEST_ASSERT(inner, chunk.count_frames(0, kEnd, 2) == 0);
        CRUCIBLE_TEST_ASSERT(inner, chunk.count_frames(kLate, kLate + 1) == 0);
        heap.release_kept();
        chunk.release_rest();
    });
    pass(test, "  flip_inside_a_step_starts_the_next_one: PASSED\n");
}

// An aarch64 host can have pages of 16 KiB or of 64 KiB.  A step gives back no part of such a page.
// A page with a live block stays whole, and the step does not walk its chunk again.  When each block
// of the page went back, the page goes back.
void step_gives_whole_pages_of_the_host(TestRunnerCtx const& test) {
    run_with_notes([](TestHeap& heap, Notes& notes) noexcept {
        TestRunnerCtx const inner = test_ctx();
        constexpr std::size_t kPart = 128;
        FullChunk chunk{heap, notes};
        std::size_t first = 0;
        core::FixedArray<std::size_t, 2> const sizes{std::size_t{16} << 10, std::size_t{64} << 10};
        for (std::size_t const bytes : sizes) {
            alloc::HostPage const host{core::ByteCount{bytes}};
            CRUCIBLE_TEST_ASSERT(inner, !heap.walks_a_chunk_on(host));
            chunk.release(first, first + kPart, 2);
            CRUCIBLE_TEST_ASSERT(inner, heap.walks_a_chunk_on(host));
            for (std::size_t step = 0; step < 3; ++step)
                heap.step_on(host);
            CRUCIBLE_TEST_ASSERT(inner, chunk.count_frames(first, first + kPart) == kPart);
            CRUCIBLE_TEST_ASSERT(inner, !heap.walks_a_chunk_on(host));
            // The first page of the host loses its last live blocks, and the others keep theirs.
            std::size_t const one = first + bytes / kPageBytes;
            chunk.release(first + 1, one, 2);
            heap.step_on(host);
            heap.step_on(host);
            CRUCIBLE_TEST_ASSERT(inner, chunk.count_frames(first, one) == 0);
            CRUCIBLE_TEST_ASSERT(inner, chunk.count_frames(one, first + kPart) == first + kPart - one);
            first += kPart;
        }
        chunk.release_rest();
    });
    pass(test, "  step_gives_whole_pages_of_the_host: PASSED\n");
}

// A page of a host with pages of 64 KiB is free, and a take uses a part of it between two steps.  The
// part counts for the whole page.  The step after the use gives no part of the page back.  After the
// page went back, a touch of one part gives a frame to each part, and two steps give all of them back.
void use_of_a_part_counts_for_the_host_page(TestRunnerCtx const& test) {
    run_with_notes([](TestHeap& heap, Notes& notes) noexcept {
        TestRunnerCtx const inner = test_ctx();
        constexpr std::size_t kPages = 16;
        constexpr std::size_t kFirst = 32;
        constexpr std::size_t kEnd = kFirst + kPages;
        alloc::HostPage const host{core::ByteCount{kPages * kPageBytes}};
        FullChunk chunk{heap, notes};
        chunk.release(kFirst, kEnd);
        heap.step_on(host);
        chunk.use_one_of(kFirst, kEnd);
        heap.step_on(host);
        CRUCIBLE_TEST_ASSERT(inner, chunk.count_frames(kFirst, kEnd) == kPages);
        heap.step_on(host);
        CRUCIBLE_TEST_ASSERT(inner, chunk.count_frames(kFirst, kEnd) == 0);
        chunk.use_one_of(kFirst, kEnd);
        chunk.give_frame(kEnd - 1);
        CRUCIBLE_TEST_ASSERT(inner, chunk.count_frames(kEnd - 1, kEnd) == 1);
        heap.step_on(host);
        heap.step_on(host);
        CRUCIBLE_TEST_ASSERT(inner, chunk.count_frames(kFirst, kEnd) == 0);
        chunk.release_rest();
    });
    pass(test, "  use_of_a_part_counts_for_the_host_page: PASSED\n");
}

// Four heaps give pages back at the same time.  Their chunks lie in the first extent of the
// window, so each give-back reads the one committed range of that extent.  Each second page of
// a round is a run of its own, so a round has many reads.
void heaps_give_pages_of_one_extent_back(TestRunnerCtx const& test) {
    auto const make_body = []() noexcept {
        return []() noexcept {
            constexpr std::size_t kPages = 64;
            constexpr std::size_t kRounds = 50;
            using PageIndex = core::Index<kPages>;
            alloc::SizeClass const page_class = page_class_of_test();
            TestHeap heap{};
            core::FixedArray<alloc::AddressWord, kPages> blocks{};
            for (std::size_t round = 0; round < kRounds; ++round) {
                for (PageIndex const index : core::IndexRange<kPages>{})
                    blocks.set(index, heap.take(page_class));
                // The odd pages go back first, and then the even ones.
                for (core::Index<2> const half : core::IndexRange<2>{}) {
                    for (PageIndex const index : core::IndexRange<kPages>{})
                        if (index.raw() % 2 != half.raw()) heap.release(page_class, blocks.at(index));
                    heap.flush();
                    heap.step();
                    heap.step();
                }
            }
        };
    };
    ::fixy::BgLoadCtx const bg{::foundation::effects::testing::bg()};
    auto const ended = ::fixy::thread::run_joined(bg, ::fixy::thread::ThreadOptions{}, make_body(), make_body(),
                                                  make_body(), make_body());
    CRUCIBLE_TEST_ASSERT(test, ended.is_ok());
    pass(test, "  heaps_give_pages_of_one_extent_back: PASSED\n");
}

// A class whose blocks fill a count of chunks.
struct ChunkFill final {
    alloc::SizeClass size_class;
    std::size_t chunks;

    [[nodiscard]] std::size_t count() const noexcept {
        return chunks * alloc::kChunkBytes / alloc::slot_bytes(size_class).raw();
    }
};

// A step walks only a chunk that can have a free page with a frame.  A slice that may walk one
// chunk stops after it, so a slice with no rest walked none.  The blocks of a class lie in three
// chunks, so a walk of the first one leaves a rest.
void step_walks_only_chunks_with_a_give(TestRunnerCtx const& test) {
    run_with_notes([](TestHeap& heap, Notes& notes) noexcept {
        TestRunnerCtx const inner = test_ctx();
        auto const has_a_walk = [&heap]() noexcept {
            return heap.walks_a_chunk_on(alloc::HostPage{::foundation::os::host_page_bytes()});
        };
        core::FixedArray<ChunkFill, 3> const fills{ChunkFill{class_of(alloc::kLastSmallClass), 3},
                                                   ChunkFill{class_of(alloc::kLastMediumClass), 3},
                                                   ChunkFill{class_of(alloc::kSizeClassCount), 3}};
        for (ChunkFill const fill : fills) {
            heap.settle();
            take_and_mark(heap, notes, fill.size_class, fill.count(), 1);
            heap.step();
            heap.step();
            CRUCIBLE_TEST_ASSERT(inner, !has_a_walk());
            release_marked(heap, notes, fill.size_class, fill.count(), 1, true);
            CRUCIBLE_TEST_ASSERT(inner, has_a_walk());
            heap.step();
            heap.step();
            CRUCIBLE_TEST_ASSERT(inner, !has_a_walk());
        }
    });
    pass(test, "  step_walks_only_chunks_with_a_give: PASSED\n");
}

// Takes the blocks of the fill, releases each one with no tick between them, and runs
// two ticks.  The first tick keeps one empty chunk for each eight chunks of the heap,
// and the second one counts the chunks that are left.  notes hold the blocks.
void take_and_give_the_surplus(TestHeap& heap, Notes& notes, ChunkFill fill) noexcept {
    TestRunnerCtx const test = test_ctx();
    std::size_t const count = fill.count();
    for (std::size_t index = 0; index < count; ++index) {
        notes.blocks.set(block_at(index), heap.take(fill.size_class));
    }
    heap.run_to_the_next_tick();
    std::size_t const owned = heap.census().chunks().raw();
    CRUCIBLE_TEST_ASSERT(test, owned >= fill.chunks);
    for (std::size_t index = 0; index < count; ++index) {
        heap.release(fill.size_class, notes.blocks.at(block_at(index)));
    }
    heap.flush();
    CRUCIBLE_TEST_ASSERT(test, heap.census().chunks().raw() == owned);
    CRUCIBLE_TEST_ASSERT(test, heap.count_empty_chunks() + 1 >= fill.chunks);
    heap.run_to_the_next_tick();
    CRUCIBLE_TEST_ASSERT(test, heap.count_empty_chunks()
                                   <= alloc::kept_empty_chunks(core::wrapping_narrow<std::uint32_t>(owned)));
    heap.run_to_the_next_tick();
    CRUCIBLE_TEST_ASSERT(test, heap.count_empty_chunks() <= alloc::kLeastKeptChunks);
}

// The surplus of the empty chunks goes back at a tick.  The heap keeps the chunks
// with the lowest addresses, and the source gives the other ones lowest first.  So
// the same takes lie in the same chunks again, when the chunks of the round before
// came in the order of their addresses.  The first two rounds make that order.
void tick_gives_the_surplus_chunks_back(TestRunnerCtx const& test) {
    run_with_notes([](TestHeap& heap, Notes& notes) noexcept {
        TestRunnerCtx const inner = test_ctx();
        // A class of the small slabs, one of the medium slabs, and a run of a whole
        // chunk.  The releases of each fill take fewer slow paths than a period: a
        // chunk of small blocks takes 256 flushes, because half a bin holds 8 KiB.
        core::FixedArray<ChunkFill, 3> const fills{ChunkFill{class_of(alloc::kLastSmallClass), 3},
                                                   ChunkFill{class_of(alloc::kLastMediumClass), 20},
                                                   ChunkFill{class_of(alloc::kSizeClassCount), 40}};
        for (ChunkFill const fill : fills) {
            for (std::size_t round = 0; round < 3; ++round)
                take_and_give_the_surplus(heap, notes, fill);
            for (std::size_t index = 0; index < fill.count(); ++index) {
                std::uint64_t const before = TestHeap::offset_of(notes.blocks.at(block_at(index)));
                alloc::AddressWord const again = heap.take(fill.size_class);
                CRUCIBLE_TEST_ASSERT(inner,
                                     TestHeap::offset_of(again) >> alloc::kChunkShift == before >> alloc::kChunkShift);
                notes.blocks.set(block_at(index), again);
            }
            for (std::size_t index = 0; index < fill.count(); ++index) {
                heap.release(fill.size_class, notes.blocks.at(block_at(index)));
            }
            heap.flush();
            heap.run_slow_paths(2 * alloc::kHeapTickPeriod);
        }
    });
    pass(test, "  tick_gives_the_surplus_chunks_back: PASSED\n");
}

// A dirty chunk brings the frames of its last owner.  The heap writes each page of
// eight chunks and gives the surplus back, and then it starts small slabs in one of
// them.  Two steps give back the pages of the units that no slab holds.
void frames_of_the_last_owner_go_back(TestRunnerCtx const& test) {
    run_with_notes([](TestHeap& heap, Notes& notes) noexcept {
        TestRunnerCtx const inner = test_ctx();
        constexpr std::size_t kWritten = 8;
        alloc::SizeClass const whole_chunk = class_of(alloc::kSizeClassCount);
        take_write_and_release(heap, notes, whole_chunk, kWritten);
        heap.run_slow_paths(2 * alloc::kHeapTickPeriod);
        CRUCIBLE_TEST_ASSERT(inner, heap.count_empty_chunks() <= alloc::kLeastKeptChunks);
        std::size_t const written_chunks = notes.uses.count;
        // The blocks of the largest small class fill the units of the small chunk
        // of the heap, and then they start a chunk that the test wrote.
        alloc::SizeClass const small = class_of(alloc::kLastSmallClass);
        std::size_t taken = 0;
        std::size_t place = written_chunks;
        while (place == written_chunks) {
            CRUCIBLE_TEST_ASSERT(inner, taken < kMostBlocks);
            alloc::AddressWord const block = heap.take(small);
            notes.blocks.set(block_at(taken), block);
            ++taken;
            std::uint64_t const chunk = TestHeap::offset_of(block) >> alloc::kChunkShift;
            for (place = 0; place < written_chunks; ++place) {
                if (notes.uses.chunks.at(ChunkOrdinal::check(place).expect("a written chunk")) == chunk) break;
            }
        }
        std::uint64_t const chunk = notes.uses.chunks.at(ChunkOrdinal::check(place).expect("a written chunk"));
        // The slab of the block holds the first unit, and no slab holds the last
        // one.
        alloc::ChunkPageIndex const last_page{core::StaticIndex<alloc::kPagesPerChunk - 1>{}};
        CRUCIBLE_TEST_ASSERT(inner, ChunkFrames{chunk}.has_frame(last_page));
        heap.step();
        CRUCIBLE_TEST_ASSERT(inner, ChunkFrames{chunk}.has_frame(last_page));
        heap.step();
        ChunkFrames const left{chunk};
        for (alloc::ChunkPageIndex const page : core::IndexRange<alloc::kPagesPerChunk>{}) {
            CRUCIBLE_TEST_ASSERT(inner, page.raw() < alloc::kPagesPerUnit || !left.has_frame(page));
        }
        for (std::size_t index = 0; index < taken; ++index)
            heap.release(small, notes.blocks.at(block_at(index)));
        heap.flush();
    });
    pass(test, "  frames_of_the_last_owner_go_back: PASSED\n");
}

// Flips, page steps and ticks inside an open HeapScope.  A block of a scope can go
// back with a push into the heap that the cell of its thread names, with no test of
// the owner.  So the heap stays with its thread while a scope is open, a live block
// of the scope keeps its bytes, and a released block is the next one of its class.
void open_scope_keeps_its_heap_over_a_step(TestRunnerCtx const& test) {
    // The value of the local box: 1 KiB, a class that no other block here has.
    struct BoxedWords final {
        core::FixedArray<std::uint64_t, 128> words{};

        [[nodiscard]] static BoxedWords numbered() noexcept {
            BoxedWords result{};
            for (core::Index<128> const index : core::IndexRange<128>{})
                result.words.set(index, index.raw() + 1);
            return result;
        }
        [[nodiscard]] bool is_numbered() const noexcept {
            bool is_each_word_right = true;
            for (core::Index<128> const index : core::IndexRange<128>{})
                is_each_word_right = is_each_word_right && words.at(index) == index.raw() + 1;
            return is_each_word_right;
        }
    };
    run_with_notes([](TestHeap& heap, Notes& notes) noexcept {
        TestRunnerCtx const inner = test_ctx();
        constexpr alloc::SizeClass kPageClass =
            alloc::class_for(alloc::Layout::of<core::FixedArray<std::uint8_t, 4096>>()).expect("a page fits a slot");
        constexpr std::size_t kWritten = 6;
        heap.run_to_the_next_tick();
        take_write_and_release(heap, notes, class_of(alloc::kSizeClassCount), kWritten);
        CRUCIBLE_TEST_ASSERT(inner, heap.count_empty_chunks() >= kWritten);
        auto const body = [](auto& scope) noexcept {
            TestRunnerCtx const in_scope = test_ctx();
            // The claim gives a thread the heap that it holds.
            TestHeap own_heap{};
            alloc::ChunkOwner const own = alloc::current_heap().self();
            auto live = scope.template allocate<kPageClass>();
            own_heap.write(kPageClass, live.address(), stamp_of(1));
            // A local box of the scope lives over the steps too.  In a build with a
            // sanitizer its storage comes from the allocator of the sanitizer.
            auto const count_live = [&scope]() noexcept {
                alloc::HeapCensus const census = scope.census();
                return census.taken_slots().raw() - census.binned_blocks().raw();
            };
            std::size_t const live_before = count_live();
            {
                auto const box = core::mint_box<BoxedWords>(scope.place(), BoxedWords::numbered());
                std::size_t const live_with_box = live_before + (alloc::kWordsPassTheBitmap ? 0 : 1);
                CRUCIBLE_TEST_ASSERT(in_scope, count_live() == live_with_box);
                for (std::size_t flip = 0; flip < 2; ++flip) {
                    TestPurger::flip();
                    TestHeap::end_task();
                    own_heap.run_slow_paths(kStepSlowPaths);
                }
                CRUCIBLE_TEST_ASSERT(in_scope, box->is_numbered() && count_live() == live_with_box);
            }
            CRUCIBLE_TEST_ASSERT(in_scope, count_live() == live_before);
            // The ticks gave the surplus back while the scope was open.
            CRUCIBLE_TEST_ASSERT(in_scope, own_heap.count_empty_chunks() <= alloc::kLeastKeptChunks);
            CRUCIBLE_TEST_ASSERT(in_scope, alloc::current_heap().has_open_scope());
            CRUCIBLE_TEST_ASSERT(in_scope, alloc::current_heap().self() == own);
            CRUCIBLE_TEST_ASSERT(in_scope, own_heap.holds(kPageClass, live.address(), stamp_of(1)));
            auto taken = scope.template allocate<kPageClass>();
            alloc::AddressWord const word = taken.address();
            CRUCIBLE_TEST_ASSERT(in_scope, alloc::current_heap().chunk_map().owner_of(word) == own);
            own_heap.write(kPageClass, word, stamp_of(2));
            scope.release(std::move(taken));
            auto again = scope.template allocate<kPageClass>();
            CRUCIBLE_TEST_ASSERT(in_scope, again.address() == word);
            CRUCIBLE_TEST_ASSERT(in_scope, own_heap.holds(kPageClass, live.address(), stamp_of(1)));
            scope.release(std::move(again));
            scope.release(std::move(live));
            return own;
        };
        alloc::ChunkOwner const owner =
            ::foundation::heap::mint_heap_scope(::foundation::effects::testing::test().alloc, body);
        CRUCIBLE_TEST_ASSERT(inner, alloc::current_heap().self() == owner);
        CRUCIBLE_TEST_ASSERT(inner, !alloc::current_heap().has_open_scope());
        // The steps gave the pages of the kept chunks back in the scope, and the
        // purge takes the pages of the other ones.
        TestPurger::purge_each_chunk();
        CRUCIBLE_TEST_ASSERT(inner, count_used_frames(notes.uses) == 0);
        static_cast<void>(heap.census());
    });
    pass(test, "  open_scope_keeps_its_heap_over_a_step: PASSED\n");
}

// The steps of the Philox order, the most blocks that it holds, and its key.
constexpr std::size_t kSequenceSteps = 6000;
constexpr std::size_t kMostHeld = 96;
constexpr std::uint64_t kSequenceKey = 0x50414745ULL;

[[nodiscard]] std::uint32_t draw_of(std::size_t index) noexcept {
    core::Philox4x32::Counter const words = core::Philox4x32::generate(std::uint64_t{index / 4}, kSequenceKey);
    return words.at(core::Index<4>::check(index % 4).expect("a word of a block lies below 4"));
}

// The FNV-1a hash of the words of a trace.
struct TraceHash final {
    std::uint64_t value = 0xcbf29ce484222325ULL;

    void add(std::uint64_t word) noexcept { value = (value ^ word) * 0x100000001b3ULL; }
};

// Releases the block at the position after a read of its bytes, and puts the last
// block at its place.
void release_held(TestHeap& heap, Notes& notes, std::size_t position, std::size_t last) noexcept {
    BlockIndex const freed = block_at(position);
    alloc::SizeClass const size_class = class_of(notes.classes.at(freed));
    CRUCIBLE_TEST_ASSERT(test_ctx(), heap.holds(size_class, notes.blocks.at(freed), notes.stamps.at(freed)));
    heap.release(size_class, notes.blocks.at(freed));
    alloc::AddressWord const moved = notes.blocks.at(block_at(last));
    std::uint8_t const moved_class = notes.classes.at(block_at(last));
    std::uint8_t const moved_stamp = notes.stamps.at(block_at(last));
    notes.blocks.set(freed, moved);
    notes.classes.set(freed, moved_class);
    notes.stamps.set(freed, moved_stamp);
}

// The turns from one slice of the test to the next, and from one flip to the next.
// Zero is never.
struct SequenceSteps final {
    std::size_t turns_per_slice = 0;
    std::size_t turns_per_flip = 0;
    // The turns from one look at the boxes to the next, up to the end of the purger.
    std::size_t turns_per_look = 0;
    std::size_t end_of_purger = 0;
};

// The hash of the class, the ordinal of the chunk and the offset in the chunk of
// each block of the order.  Each tenth turn ends a task, where the heap reads the
// epoch, so a flip lets the heap run its own steps too.
[[nodiscard]] std::uint64_t run_sequence(TestHeap& heap, Notes& notes, SequenceSteps steps) noexcept {
    constexpr alloc::PageSliceBound kSlice{.map_entries = 64, .chunks = 2, .runs = 3, .pages = alloc::kPagesPerChunk};
    TraceHash hash{};
    alloc::PageCursor cursor{};
    std::size_t held = 0;
    notes.uses.count = 0;
    for (std::size_t turn = 0; turn < kSequenceSteps; ++turn) {
        std::uint32_t const word = draw_of(turn);
        if (held == 0 || ((word & 1) != 0 && held < kMostHeld)) {
            // Small and medium classes, so that few chunks hold the order.
            alloc::SizeClass const size_class = class_of(1 + (word >> 8) % alloc::kLastMediumClass);
            alloc::AddressWord const block = heap.take(size_class);
            heap.write(size_class, block, stamp_of(turn));
            notes.blocks.set(block_at(held), block);
            notes.classes.set(block_at(held), size_class.number);
            notes.stamps.set(block_at(held), stamp_of(turn));
            ++held;
            std::uint64_t const offset = TestHeap::offset_of(block);
            hash.add(size_class.number);
            hash.add(notes.uses.ordinal_of(offset >> alloc::kChunkShift).raw());
            hash.add(offset & (alloc::kChunkBytes - 1));
        } else {
            release_held(heap, notes, (word >> 8) % held, held - 1);
            --held;
        }
        if (steps.turns_per_slice != 0 && turn % steps.turns_per_slice == 0) cursor = heap.step_slice(cursor, kSlice);
        if (steps.turns_per_flip != 0 && turn % steps.turns_per_flip == 0) TestPurger::flip();
        if (steps.turns_per_look != 0) {
            if (turn < steps.end_of_purger && turn % steps.turns_per_look == 0) TestPurger::serve_boxes();
            if (turn == steps.end_of_purger) TestPurger::close_boxes();
        }
        if (turn % 10 == 0) TestHeap::end_task();
        if (turn % 64 == 0) static_cast<void>(heap.census());
    }
    for (; held != 0; --held)
        release_held(heap, notes, held - 1, held - 1);
    heap.flush();
    return hash.value;
}

// The count of the classes of the blocks of the phase below.  The phase leaves the class of the
// slow paths out, so these use pages of their own.  The ticks between two flips empty each idle
// bin, which takes at most eight, and give the steps of the heap their slices.
constexpr std::uint32_t kPhaseClasses = 32;
constexpr std::uint64_t kPhaseTicks = 10;
[[nodiscard]] alloc::SizeClass draw_phase_class(std::size_t index) noexcept {
    std::uint32_t const drawn = 1 + draw_of(index) % kPhaseClasses;
    return class_of(drawn < kSlowPathClass.number ? drawn : drawn + 1);
}
// The pages of the blocks that the slow paths of the test use.
constexpr std::size_t kSlowPathPages = 3;

// A phase takes blocks of many classes and ends them in a random order, and the thread
// goes on with small work.  The blocks in the idle bins hold most chunks of the phase at
// the first flip.  The ticks empty those bins, so the heap gives the chunks up between two
// flips.  After three flips no page of the phase has a frame.  The test turns the flips
// itself and reads no clock, so it holds the count of the flips and not the seconds.
void ended_phase_goes_back_in_three_flips(TestRunnerCtx const& test) {
    run_with_notes([](TestHeap& heap, Notes& notes) noexcept {
        heap.settle();
        notes.uses.count = 0;
        for (std::size_t index = 0; index < kMostBlocks; ++index) {
            alloc::SizeClass const size_class = draw_phase_class(index);
            alloc::AddressWord const block = heap.take(size_class);
            heap.write(size_class, block, stamp_of(index));
            notes.blocks.set(block_at(index), block);
            notes.classes.set(block_at(index), size_class.number);
            notes.stamps.set(block_at(index), stamp_of(index));
            notes.uses.mark(TestHeap::offset_of(block), alloc::slot_bytes(size_class).raw(), false);
        }
        for (std::size_t held = kMostBlocks; held != 0; --held)
            release_held(heap, notes, draw_of(kMostBlocks + held) % held, held - 1);
        heap.run_slow_paths(alloc::kHeapTickPeriod);
        for (int flip = 0; flip < 3; ++flip) {
            TestPurger::flip();
            heap.run_slow_paths(kPhaseTicks * alloc::kHeapTickPeriod);
        }
        CRUCIBLE_TEST_ASSERT(test_ctx(), count_used_frames(notes.uses) <= kSlowPathPages);
        static_cast<void>(heap.census());
    });
    pass(test, "  ended_phase_goes_back_in_three_flips: PASSED\n");
}

void steps_change_no_address(TestRunnerCtx const& test) {
    auto const hash_with = [](SequenceSteps steps) noexcept {
        core::Atomic<std::uint64_t> hash{0};
        run_with_notes([&hash, steps](TestHeap& heap, Notes& notes) noexcept {
            hash.store_release(run_sequence(heap, notes, steps));
        });
        return hash.load_acquire();
    };
    std::uint64_t const with_none = hash_with(SequenceSteps{});
    CRUCIBLE_TEST_ASSERT(test, hash_with(SequenceSteps{.turns_per_slice = 97}) == with_none);
    CRUCIBLE_TEST_ASSERT(test, hash_with(SequenceSteps{.turns_per_slice = 1}) == with_none);
    CRUCIBLE_TEST_ASSERT(test, hash_with(SequenceSteps{.turns_per_flip = 50}) == with_none);
    CRUCIBLE_TEST_ASSERT(test, hash_with(SequenceSteps{.turns_per_slice = 7, .turns_per_flip = 11}) == with_none);
    // The purger serves the boxes soon, late, or only up to the middle of the order.
    core::FixedArray<SequenceSteps, 4> const purgers{
        SequenceSteps{.turns_per_flip = 50, .turns_per_look = 1, .end_of_purger = kSequenceSteps - 1},
        SequenceSteps{.turns_per_flip = 50, .turns_per_look = 37, .end_of_purger = kSequenceSteps - 1},
        SequenceSteps{.turns_per_flip = 11, .turns_per_look = 400, .end_of_purger = kSequenceSteps - 1},
        SequenceSteps{.turns_per_flip = 50, .turns_per_look = 23, .end_of_purger = kSequenceSteps / 2}};
    for (SequenceSteps const& purger : purgers)
        CRUCIBLE_TEST_ASSERT(test, hash_with(purger) == with_none);
    pass(test, "  steps_change_no_address: PASSED\n");
}

// Brings the free runs of a case into the boxes, which then wait for the purger.
void fill_the_boxes(TestHeap& heap) noexcept {
    heap.step();
    TestPurger::flip();
    TestHeap::end_task();
}

// Takes, writes and releases count blocks of the class, and brings their pages into the boxes of the heap.
void bring_into_the_box(TestHeap& heap, Notes& notes, alloc::SizeClass size_class, std::size_t count) noexcept {
    take_write_and_release(heap, notes, size_class, count);
    fill_the_boxes(heap);
    CRUCIBLE_TEST_ASSERT(test_ctx(), heap.has_open_box() && frames_agree(notes.uses, true));
}

// Leaves a slow heap with no due page some slow paths before a tick.  A box that the heap fills then waits for less
// than kPathsToAnAnswer at that tick.  The heap can be busy at the first look here, because many slow paths came
// before it.  Its small slices end their step then, and the heap is slow at the second look.  So its next step
// starts with the first chunk.
void settle_before_a_tick(TestHeap& heap) noexcept {
    core::FixedArray<std::uint64_t, 2> const paths_after_a_look{240, 16};
    heap.run_up_to_a_tick(60 + 240 + 16);
    for (std::uint64_t const paths : paths_after_a_look) {
        TestPurger::flip();
        TestHeap::end_task();
        for (std::uint64_t path = 0; path < paths; ++path)
            heap.run_flushed_slow_path();
    }
    heap.flush();
    heap.step();
    heap.step();
}

// The same for whole chunks, so that the next tick lets them go out of the boxes.  An ended heap of the same slot
// left the count of that tick in the boxes, and the tick has a call of its own all the same.
void bring_chunks_into_the_boxes(TestHeap& heap, Notes& notes, std::size_t count) noexcept {
    alloc::SizeClass const whole_chunk = class_of(alloc::kSizeClassCount);
    take_and_write(heap, notes, whole_chunk, count);
    settle_before_a_tick(heap);
    heap.plant_a_spent_call((heap.count_ticks() + 1) * alloc::kHeapTickPeriod);
    release_each(heap, notes, whole_chunk, count);
    fill_the_boxes(heap);
    CRUCIBLE_TEST_ASSERT(test_ctx(), heap.has_open_box() && frames_agree(notes.uses, true));
}

// True when a page of the block of the notes has a frame.
[[nodiscard]] bool has_frame_at(alloc::AddressWord block) noexcept {
    std::uint64_t const offset = TestHeap::offset_of(block);
    return ChunkFrames{offset >> alloc::kChunkShift}.has_frame(
        alloc::ChunkPageIndex::mask(offset >> alloc::kPageShift));
}

// A slow heap makes no call while a purger serves the boxes and no slice is due.  One slice fills each box, one
// call of the purger gives the runs of one box back, and one look gives those of each box.  So the five boxes of
// the runs need three looks.  The heap fills its boxes again only after a look.
void purger_gives_the_runs_of_the_boxes_back(TestRunnerCtx const& test) {
    if (!has_large_slices()) return;
    run_with_notes([](TestHeap& heap, Notes& notes) noexcept {
        TestRunnerCtx const inner = test_ctx();
        settle_beside_a_purger(heap);
        PageRuns runs{heap, notes, RunPlaces::more_than_the_boxes};
        heap.step();
        TestPurger::flip();
        TestHeap::end_task();
        std::size_t left = runs.count_left();
        constexpr std::size_t kRunsOfALook = alloc::kBoxesOfHeap * alloc::kRunsOfBox;
        for (std::size_t look = 0; look < 3; ++look) {
            std::size_t const filled = look == 2 ? 1 : alloc::kBoxesOfHeap;
            // The first slice after a look fills the boxes, and the next one finds them full and is not due.
            for (std::uint64_t path = 0; path < alloc::kPageSliceGap && heap.count_waiting_boxes() == 0; ++path)
                heap.run_flushed_slow_path();
            CRUCIBLE_TEST_ASSERT(inner, heap.count_waiting_boxes() == filled);
            for (std::uint64_t path = 0; path < alloc::kPageSliceGap; ++path)
                heap.run_flushed_slow_path();
            CRUCIBLE_TEST_ASSERT(inner, runs.count_left() == left);
            alloc::BoxService service = alloc::BoxService::has_rest;
            while (service == alloc::BoxService::has_rest) {
                service = TestPurger::serve_boxes();
                std::size_t const after = runs.count_left();
                CRUCIBLE_TEST_ASSERT(inner, after <= left && left - after <= alloc::kRunsOfBox);
                left = after;
            }
            constexpr std::size_t kRuns = count_blocks_of(RunPlaces::more_than_the_boxes) / 2;
            CRUCIBLE_TEST_ASSERT(inner, left == kRuns - core::min(kRuns, (look + 1) * kRunsOfALook));
            // The boxes tell the purger that the step goes on, while runs are left behind them.
            CRUCIBLE_TEST_ASSERT(inner, (service == alloc::BoxService::step_goes_on) == (left != 0));
            CRUCIBLE_TEST_ASSERT(inner, TestPurger::serve_boxes() == alloc::BoxService::found_none);
        }
        TestPurger::close_boxes();
        runs.end();
    });
    pass(test, "  purger_gives_the_runs_of_the_boxes_back: PASSED\n");
}

// A box that came back takes the next runs, while the purger still has the others.
void one_free_box_takes_the_next_runs(TestRunnerCtx const& test) {
    if (!has_large_slices()) return;
    run_with_notes([](TestHeap& heap, Notes& notes) noexcept {
        TestRunnerCtx const inner = test_ctx();
        settle_beside_a_purger(heap);
        PageRuns runs{heap, notes, RunPlaces::more_than_the_boxes};
        fill_the_boxes(heap);
        CRUCIBLE_TEST_ASSERT(inner, heap.count_waiting_boxes() == alloc::kBoxesOfHeap);
        CRUCIBLE_TEST_ASSERT(inner, TestPurger::serve_boxes() == alloc::BoxService::has_rest);
        CRUCIBLE_TEST_ASSERT(inner, heap.count_waiting_boxes() == alloc::kBoxesOfHeap - 1);
        heap.run_slow_paths(2 * alloc::kPageSliceGap);
        CRUCIBLE_TEST_ASSERT(inner, heap.count_waiting_boxes() == alloc::kBoxesOfHeap);
        TestPurger::close_boxes();
        runs.end();
    });
    pass(test, "  one_free_box_takes_the_next_runs: PASSED\n");
}

// No page lies in two boxes.  The live blocks before the runs bring the end of each box into the middle of a
// unit.  A flip finds boxes that wait, and the next step starts only after the answer for each of them.
void no_page_lies_in_two_boxes(TestRunnerCtx const& test) {
    if (!has_large_slices()) return;
    run_with_notes([](TestHeap& heap, Notes& notes) noexcept {
        TestRunnerCtx const inner = test_ctx();
        core::FixedArray<RunPlaces, 2> const cases{RunPlaces::runs_of_the_boxes, RunPlaces::more_than_the_boxes};
        for (RunPlaces const places : cases) {
            settle_beside_a_purger(heap);
            core::FixedArray<alloc::AddressWord, 3> before{};
            for (core::Index<3> const index : core::IndexRange<3>{})
                before.set(index, heap.take(page_class_of_test()));
            PageRuns runs{heap, notes, places};
            fill_the_boxes(heap);
            for (std::size_t look = 0; look < 8; ++look) {
                CRUCIBLE_TEST_ASSERT(inner, !heap.has_page_in_two_runs());
                if (look != 0) TestPurger::serve_boxes();
                TestPurger::flip();
                heap.run_slow_paths(2 * alloc::kPageSliceGap);
            }
            runs.end();
            for (alloc::AddressWord const block : before)
                heap.release(page_class_of_test(), block);
        }
        TestPurger::close_boxes();
    });
    pass(test, "  no_page_lies_in_two_boxes: PASSED\n");
}

// A look tells of a step that goes on when one of its boxes came from such a step, also when a later call of
// the look serves a box of a different step.
void look_tells_of_each_of_its_boxes(TestRunnerCtx const& test) {
    if (!has_large_slices()) return;
    run_with_notes([](TestHeap& heap, Notes& notes) noexcept {
        TestRunnerCtx const inner = test_ctx();
        settle_beside_a_purger(heap);
        PageRuns runs{heap, notes, RunPlaces::runs_of_the_boxes};
        fill_the_boxes(heap);
        CRUCIBLE_TEST_ASSERT(inner, heap.count_waiting_boxes() == alloc::kBoxesOfHeap);
        // The last box of the slice is the first one of the chain.
        heap.with_run_box([](alloc::RunBox& box) noexcept { box.note_step_rest(alloc::StepRest::more_chunks); },
                          kLastBox);
        CRUCIBLE_TEST_ASSERT(inner, TestPurger::serve_boxes() == alloc::BoxService::has_rest);
        CRUCIBLE_TEST_ASSERT(inner, TestPurger::serve_boxes() == alloc::BoxService::step_goes_on);
        CRUCIBLE_TEST_ASSERT(inner, TestPurger::serve_boxes() == alloc::BoxService::found_none);
        TestPurger::close_boxes();
        runs.end();
    });
    pass(test, "  look_tells_of_each_of_its_boxes: PASSED\n");
}

// A busy heap makes the calls of its slices itself, also beside a purger that serves the boxes.
void busy_heap_beside_a_purger_makes_its_own_calls(TestRunnerCtx const& test) {
    if (!has_large_slices()) return;
    run_with_notes([](TestHeap& heap, Notes& notes) noexcept {
        TestRunnerCtx const inner = test_ctx();
        settle_beside_a_purger(heap);
        PageRuns runs{heap, notes, RunPlaces::each_second_page};
        TestPurger::flip();
        heap.run_to_slow_path(heap.count_slow_paths() + alloc::kBusyHeapPaths);
        TestPurger::flip();
        CRUCIBLE_TEST_ASSERT(inner, runs.most_of_a_slice() == alloc::kBusyPageSlice.runs && !heap.has_open_box());
        TestPurger::close_boxes();
        runs.end();
    });
    pass(test, "  busy_heap_beside_a_purger_makes_its_own_calls: PASSED\n");
}

// While each box waits for the purger, the heap gives the runs of one slice back in each kPageSliceGap slow paths.
// It starts when the slow paths of the slices went by that the boxes stand for.  When the step has no rest, the
// heap waits for an answer in kPathsToAnAnswer slow paths.  Then it takes its boxes back, and it makes one call
// for each of them.
void heap_with_no_answer_makes_its_own_calls(TestRunnerCtx const& test) {
    if (!has_large_slices()) return;
    run_with_notes([](TestHeap& heap, Notes& notes) noexcept {
        TestRunnerCtx const inner = test_ctx();
        settle_beside_a_purger(heap);
        PageRuns runs{heap, notes, RunPlaces::each_second_page_of_32_mib};
        // A look here, so the heap has few slow paths at the next one, and it is slow.
        TestPurger::flip();
        TestHeap::end_task();
        fill_the_boxes(heap);
        std::size_t left = runs.count_left();
        for (std::uint64_t path = 0; path < alloc::kPageSliceGap; ++path)
            heap.run_flushed_slow_path();
        CRUCIBLE_TEST_ASSERT(inner, runs.count_left() == left);
        constexpr std::size_t kInTheBoxes = alloc::kBoxesOfHeap * alloc::kRunsOfBox;
        std::size_t most = 0;
        std::size_t paths = 0;
        // The slices of the rest, the wait, and one slice for each box.
        std::size_t const slices = (left - kInTheBoxes) / alloc::kPageSlice.runs + 2 + alloc::kBoxesOfHeap;
        std::size_t const enough = slices * alloc::kPageSliceGap + alloc::kPathsToAnAnswer;
        while (left != 0 && paths < enough) {
            heap.run_flushed_slow_path();
            std::size_t const after = runs.count_left();
            most = core::max(most, left - after);
            left = after;
            ++paths;
            CRUCIBLE_TEST_ASSERT(inner, left <= kInTheBoxes || heap.count_waiting_boxes() == alloc::kBoxesOfHeap);
        }
        CRUCIBLE_TEST_ASSERT(inner, left == 0 && most == alloc::kPageSlice.runs && !heap.has_open_box());
        CRUCIBLE_TEST_ASSERT(inner, TestPurger::serve_boxes() == alloc::BoxService::found_none);
        TestPurger::close_boxes();
        runs.end();
    });
    pass(test, "  heap_with_no_answer_makes_its_own_calls: PASSED\n");
}

// An answer for one box starts the wait for the other one again.
void answer_starts_the_wait_again(TestRunnerCtx const& test) {
    if (!has_large_slices()) return;
    run_with_notes([](TestHeap& heap, Notes& notes) noexcept {
        TestRunnerCtx const inner = test_ctx();
        settle_beside_a_purger(heap);
        PageRuns runs{heap, notes, RunPlaces::runs_of_the_boxes};
        fill_the_boxes(heap);
        auto const run_paths = [&heap](std::uint32_t count) noexcept {
            for (std::uint32_t path = 0; path < count; ++path)
                heap.run_flushed_slow_path();
        };
        constexpr std::uint32_t kHalfOfTheWait = alloc::kPathsToAnAnswer / 2;
        run_paths(kHalfOfTheWait);
        CRUCIBLE_TEST_ASSERT(inner, heap.count_waiting_boxes() == alloc::kBoxesOfHeap);
        TestPurger::serve_boxes();
        run_paths(kHalfOfTheWait + 2 * alloc::kPageSliceGap);
        CRUCIBLE_TEST_ASSERT(inner, heap.count_waiting_boxes() == alloc::kBoxesOfHeap - 1);
        run_paths(kHalfOfTheWait + alloc::kPageSliceGap);
        CRUCIBLE_TEST_ASSERT(inner, !heap.has_open_box() && runs.count_left() == 0);
        TestPurger::close_boxes();
        runs.end();
    });
    pass(test, "  answer_starts_the_wait_again: PASSED\n");
}

// Who makes the calls beside a burst.
enum class Caller : std::uint8_t {
    heap,
    purger,
};

// The free runs that keep their frames after two bursts of slow paths, each one behind a flip.  The thread
// sleeps after a burst, and only then the purger looks at the boxes.
[[nodiscard]] std::size_t count_left_after_bursts(TestHeap& heap, Notes& notes, Caller caller,
                                                  std::uint64_t paths) noexcept {
    if (caller == Caller::purger) {
        settle_beside_a_purger(heap);
    } else {
        heap.settle_slow();
        heap.flush();
        heap.step();
        heap.step();
    }
    PageRuns runs{heap, notes, RunPlaces::each_second_page_of_32_mib};
    TestPurger::flip();
    TestHeap::end_task();
    heap.step();
    for (int burst = 0; burst < 2; ++burst) {
        TestPurger::flip();
        for (std::uint64_t path = 0; path < paths; ++path)
            heap.run_flushed_slow_path();
        if (caller == Caller::purger) TestPurger::serve_each_box();
    }
    std::size_t const left = runs.count_left();
    if (caller == Caller::purger) TestPurger::close_boxes();
    runs.end();
    return left;
}

// A thread can have many slow paths in less time than the purger needs for its look, and then it sleeps.  Its heap
// keeps no more pages than with own calls, apart from the runs that a box has no room for.
void burst_before_a_sleep_gives_the_pages_back(TestRunnerCtx const& test) {
    if (!has_large_slices()) return;
    core::FixedArray<std::uint64_t, 4> const bursts{5, 12, 60, 200};
    for (std::uint64_t const paths : bursts) {
        run_with_notes([paths](TestHeap& heap, Notes& notes) noexcept {
            std::size_t const with_own_calls = count_left_after_bursts(heap, notes, Caller::heap, paths);
            std::size_t const with_a_purger = count_left_after_bursts(heap, notes, Caller::purger, paths);
            // A burst fills each box one time, because the purger looks only behind it.
            constexpr std::size_t kNoRoom = alloc::kBoxesOfHeap * (alloc::kPageSlice.runs - alloc::kRunsOfBox);
            CRUCIBLE_TEST_ASSERT(test_ctx(), with_a_purger <= with_own_calls + 2 * kNoRoom);
        });
    }
    pass(test, "  burst_before_a_sleep_gives_the_pages_back: PASSED\n");
}

// The takes of each page of a box end its runs, so the purger finds nothing in it.
void takes_of_each_page_empty_the_box(TestRunnerCtx const& test) {
    if (!has_large_slices()) return;
    run_with_notes([](TestHeap& heap, Notes& notes) noexcept {
        TestRunnerCtx const inner = test_ctx();
        settle_beside_a_purger(heap);
        bring_into_the_box(heap, notes, page_class_of_test(), alloc::kPagesPerUnit);
        core::FixedArray<alloc::AddressWord, alloc::kPagesPerUnit> blocks{};
        for (core::Index<alloc::kPagesPerUnit> const index : core::IndexRange<alloc::kPagesPerUnit>{})
            blocks.set(index, heap.take(page_class_of_test()));
        CRUCIBLE_TEST_ASSERT(inner, !heap.has_open_box());
        CRUCIBLE_TEST_ASSERT(inner, TestPurger::serve_boxes() == alloc::BoxService::found_none);
        for (alloc::AddressWord const block : blocks)
            heap.release(page_class_of_test(), block);
        TestPurger::close_boxes();
    });
    pass(test, "  takes_of_each_page_empty_the_box: PASSED\n");
}

// The same for the runs of both boxes.  A page of the second box that stayed in it would lose its bytes at the
// next call.
void takes_of_each_page_empty_both_boxes(TestRunnerCtx const& test) {
    if (!has_large_slices()) return;
    run_with_notes([](TestHeap& heap, Notes& notes) noexcept {
        TestRunnerCtx const inner = test_ctx();
        settle_beside_a_purger(heap);
        PageRuns runs{heap, notes, RunPlaces::runs_of_the_boxes};
        fill_the_boxes(heap);
        CRUCIBLE_TEST_ASSERT(inner, heap.count_waiting_boxes() == alloc::kBoxesOfHeap);
        // The heap gives its lowest free pages first, so these takes get each page of the runs.
        constexpr std::size_t kTakes = count_blocks_of(RunPlaces::runs_of_the_boxes);
        core::FixedArray<alloc::AddressWord, kTakes> blocks{};
        for (core::Index<kTakes> const index : core::IndexRange<kTakes>{}) {
            blocks.set(index, heap.take(page_class_of_test()));
            heap.write(page_class_of_test(), blocks.at(index), stamp_of(index.raw()));
        }
        CRUCIBLE_TEST_ASSERT(inner, !heap.has_open_box());
        CRUCIBLE_TEST_ASSERT(inner, TestPurger::serve_boxes() == alloc::BoxService::found_none);
        for (core::Index<kTakes> const index : core::IndexRange<kTakes>{}) {
            CRUCIBLE_TEST_ASSERT(inner, heap.holds(page_class_of_test(), blocks.at(index), stamp_of(index.raw())));
            heap.release(page_class_of_test(), blocks.at(index));
        }
        TestPurger::close_boxes();
        runs.end();
    });
    pass(test, "  takes_of_each_page_empty_both_boxes: PASSED\n");
}

// A take of a page of the box keeps its bytes over the call of the purger, and the call gives each other
// page back.  When the call came first, the take finds the page clean.
void take_settles_the_box(TestRunnerCtx const& test) {
    if (!has_large_slices()) return;
    run_with_notes([](TestHeap& heap, Notes& notes) noexcept {
        TestRunnerCtx const inner = test_ctx();
        for (alloc::SizeClass const size_class : class_of_each_kind()) {
            for (bool const is_served : core::FixedArray<bool, 2>{false, true}) {
                settle_beside_a_purger(heap);
                std::size_t const count = 2 * std::size_t{alloc::bin_capacity(size_class)} + kFewestBlocks;
                bring_into_the_box(heap, notes, size_class, count);
                alloc::AddressWord const last = notes.blocks.at(block_at(count - 1));
                if (is_served) {
                    TestPurger::serve_boxes();
                    CRUCIBLE_TEST_ASSERT(inner, frames_agree(notes.uses, false));
                }
                alloc::AddressWord const block = heap.take(size_class);
                CRUCIBLE_TEST_ASSERT(inner, has_frame_at(block) != is_served);
                heap.write(size_class, block, stamp_of(count));
                TestPurger::serve_boxes();
                CRUCIBLE_TEST_ASSERT(inner, heap.holds(size_class, block, stamp_of(count)) && !has_frame_at(last));
                heap.release(size_class, block);
            }
        }
        TestPurger::close_boxes();
    });
    pass(test, "  take_settles_the_box: PASSED\n");
}

// A page that left the box for a take waits one step after its next release, and it goes back in the step
// after that.  So the take leaves no mark on it, neither the one of its wait nor the one of the call that gave
// it back.  The takes of a class with slabs fill a whole slab, which leaves the slab heap of its class then.
// With a live block and a free slot, the slab goes neither empty nor full, so its record keeps the marks.
void used_page_of_the_box_waits_one_more_step(TestRunnerCtx const& test) {
    if (!has_large_slices()) return;
    run_with_notes([](TestHeap& heap, Notes& notes) noexcept {
        TestRunnerCtx const inner = test_ctx();
        auto const run = [&heap, &notes, &inner](alloc::SizeClass size_class, std::size_t count,
                                                 bool is_served) noexcept {
            bring_into_the_box(heap, notes, size_class, count);
            alloc::AddressWord const first = notes.blocks.at(block_at(0));
            if (is_served) TestPurger::serve_boxes();
            take_write_and_release(heap, notes, size_class, count);
            CRUCIBLE_TEST_ASSERT(inner, notes.blocks.at(block_at(0)) == first);
            TestPurger::serve_boxes();
            heap.step();
            CRUCIBLE_TEST_ASSERT(inner, frames_agree(notes.uses, true));
            heap.step();
            CRUCIBLE_TEST_ASSERT(inner, frames_agree(notes.uses, false));
        };
        for (alloc::SizeClass const size_class : class_of_each_kind()) {
            std::size_t const count =
                size_class.value().raw() <= alloc::kLastMediumClass ? alloc::slab_slots(size_class) : kFewestBlocks;
            for (bool const is_served : core::FixedArray<bool, 2>{false, true}) {
                settle_beside_a_purger(heap);
                run(size_class, count, is_served);
                settle_beside_a_purger(heap);
                alloc::AddressWord const live = heap.take(size_class);
                run(size_class, count - 2, is_served);
                heap.release(size_class, live);
            }
        }
        TestPurger::close_boxes();
    });
    pass(test, "  used_page_of_the_box_waits_one_more_step: PASSED\n");
}

// One slice beside a purger fills each box with at most the pages of one call of the purger.  A take can wait
// for that whole call, and for no more.
void box_holds_the_pages_of_one_call(TestRunnerCtx const& test) {
    if (!has_large_slices()) return;
    run_with_notes([](TestHeap& heap, Notes& notes) noexcept {
        TestRunnerCtx const inner = test_ctx();
        constexpr std::size_t kFullBoxes = alloc::kBoxesOfHeap;
        settle_beside_a_purger(heap);
        bring_into_the_box(heap, notes, class_of(alloc::kSizeClassCount),
                           kFullBoxes * kMostPagesOfSlice / alloc::kPagesPerChunk);
        for (alloc::BoxPlace const place : core::IndexRange<alloc::kBoxesOfHeap>{}) {
            std::size_t const pages = heap.with_run_box(
                [](alloc::RunBox const& box) noexcept {
                    std::size_t sum = 0;
                    for (alloc::BoxedRun const& run : box.runs())
                        sum += run.count();
                    return sum;
                },
                place);
            CRUCIBLE_TEST_ASSERT(inner, pages == kMostPagesOfSlice);
        }
        for (std::size_t call = 1; call <= kFullBoxes; ++call) {
            CRUCIBLE_TEST_ASSERT(
                inner, TestPurger::serve_boxes()
                           == (call == kFullBoxes ? alloc::BoxService::served_each : alloc::BoxService::has_rest));
            CRUCIBLE_TEST_ASSERT(inner, count_used_frames(notes.uses) == (kFullBoxes - call) * kMostPagesOfSlice);
        }
        TestPurger::close_boxes();
    });
    pass(test, "  box_holds_the_pages_of_one_call: PASSED\n");
}

// Before a tick gives a chunk of the box to the source, the heap makes the call for the box itself.  So no
// page of the chunk waits for the purge of a dirty chunk, and a later look of the purger drops no byte of its
// next owner.
void chunk_leaves_the_box_before_the_heap(TestRunnerCtx const& test) {
    if (!has_large_slices()) return;
    run_with_notes([](TestHeap& heap, Notes& notes) noexcept {
        TestRunnerCtx const inner = test_ctx();
        alloc::SizeClass const whole_chunk = class_of(alloc::kSizeClassCount);
        constexpr std::size_t kChunks = alloc::kPageSlice.pages / alloc::kPagesPerChunk;
        settle_beside_a_purger(heap);
        bring_chunks_into_the_boxes(heap, notes, kChunks);
        CRUCIBLE_TEST_ASSERT(inner, heap.count_waiting_boxes() == 1);
        heap.run_to_the_next_tick();
        CRUCIBLE_TEST_ASSERT(inner, heap.count_empty_chunks() <= alloc::kLeastKeptChunks);
        CRUCIBLE_TEST_ASSERT(inner, !heap.has_open_box() && count_used_frames(notes.uses) == 0);
        for (std::size_t index = 0; index < kChunks; ++index) {
            notes.blocks.set(block_at(index), heap.take(whole_chunk));
            heap.write(whole_chunk, notes.blocks.at(block_at(index)), stamp_of(index));
        }
        CRUCIBLE_TEST_ASSERT(inner, TestPurger::serve_boxes() == alloc::BoxService::found_none);
        for (std::size_t index = 0; index < kChunks; ++index) {
            CRUCIBLE_TEST_ASSERT(inner, heap.holds(whole_chunk, notes.blocks.at(block_at(index)), stamp_of(index)));
            heap.release(whole_chunk, notes.blocks.at(block_at(index)));
        }
        TestPurger::close_boxes();
    });
    pass(test, "  chunk_leaves_the_box_before_the_heap: PASSED\n");
}

// One tick lets the chunks of both boxes go.  The heap makes the call for one box, and the pages of the
// other leave with their chunks.  So a later look of the purger drops no byte of the next owner of a chunk.
void one_tick_lets_the_chunks_of_some_boxes_go(TestRunnerCtx const& test) {
    if (!has_large_slices()) return;
    run_with_notes([](TestHeap& heap, Notes& notes) noexcept {
        TestRunnerCtx const inner = test_ctx();
        alloc::SizeClass const whole_chunk = class_of(alloc::kSizeClassCount);
        constexpr std::size_t kBoxes = alloc::kBoxesOfHeap;
        constexpr std::size_t kChunks = kBoxes * kMostPagesOfSlice / alloc::kPagesPerChunk;
        settle_beside_a_purger(heap);
        bring_chunks_into_the_boxes(heap, notes, kChunks);
        CRUCIBLE_TEST_ASSERT(inner, heap.count_waiting_boxes() == kBoxes);
        heap.run_to_the_next_tick();
        CRUCIBLE_TEST_ASSERT(inner, heap.count_empty_chunks() <= alloc::kLeastKeptChunks);
        CRUCIBLE_TEST_ASSERT(inner, count_used_frames(notes.uses) == (kBoxes - 1) * kMostPagesOfSlice);
        for (std::size_t index = 0; index < kChunks; ++index) {
            notes.blocks.set(block_at(index), heap.take(whole_chunk));
            heap.write(whole_chunk, notes.blocks.at(block_at(index)), stamp_of(index));
        }
        TestPurger::serve_each_box();
        for (std::size_t index = 0; index < kChunks; ++index) {
            CRUCIBLE_TEST_ASSERT(inner, heap.holds(whole_chunk, notes.blocks.at(block_at(index)), stamp_of(index)));
            heap.release(whole_chunk, notes.blocks.at(block_at(index)));
        }
        TestPurger::close_boxes();
    });
    pass(test, "  one_tick_lets_the_chunks_of_some_boxes_go: PASSED\n");
}

// A heap with a surplus for its next tick.  Its first box holds whole chunks that the tick lets go, and its
// second one some pages behind them, which are in the uses of the notes.
class SurplusInABox final {
public:
    SurplusInABox(TestHeap& heap, Notes& notes) noexcept : heap_{heap}, notes_{notes} {
        alloc::SizeClass const whole_chunk = class_of(alloc::kSizeClassCount);
        alloc::SizeClass const page_class = page_class_of_test();
        constexpr std::size_t kChunks = kMostPagesOfSlice / alloc::kPagesPerChunk;
        settle_beside_a_purger(heap);
        core::FixedArray<alloc::AddressWord, kChunks> chunks{};
        std::uint64_t highest = 0;
        for (core::Index<kChunks> const index : core::IndexRange<kChunks>{}) {
            chunks.set(index, heap.take(whole_chunk));
            heap.write(whole_chunk, chunks.at(index), stamp_of(index.raw()));
            highest = core::max(highest, TestHeap::offset_of(chunks.at(index)));
        }
        // The pages behind the chunks: each second one goes back.  The ones before them stay live.
        notes.uses.count = 0;
        for (std::size_t behind = 0; behind < 2 * alloc::kRunsOfBox; ++taken_) {
            alloc::AddressWord const block = heap.take(page_class);
            heap.write(page_class, block, stamp_of(taken_));
            bool const is_free = TestHeap::offset_of(block) > highest && behind++ % 2 != 0;
            notes.blocks.set(block_at(taken_), block);
            notes.stamps.set(block_at(taken_), is_free ? std::uint8_t{0} : stamp_of(taken_));
            if (is_free) notes.uses.mark(TestHeap::offset_of(block), kPageBytes, false);
        }
        settle_before_a_tick(heap);
        for (alloc::AddressWord const block : chunks)
            heap.release(whole_chunk, block);
        release_(true);
        fill_the_boxes(heap);
        CRUCIBLE_TEST_ASSERT(test_ctx(), heap.count_waiting_boxes() == 2);
        ticks_ = heap.count_ticks();
    }

    // Brings the heap of the thread to its last slow path before the tick.
    static void run_up_to_the_tick(TestHeap& heap) noexcept {
        while ((heap.count_slow_paths() + 1) % alloc::kHeapTickPeriod != 0)
            heap.run_flushed_slow_path();
        CRUCIBLE_TEST_ASSERT(test_ctx(), heap.count_waiting_boxes() == 2);
    }
    // The slow path of the tick is a take of a page behind the chunks, which lies in the second box.  It gives
    // the block.
    [[nodiscard]] static alloc::AddressWord take_at_the_tick(TestHeap& heap) noexcept {
        std::uint64_t const before = heap.count_ticks();
        heap.flush();
        alloc::AddressWord const block = heap.take(page_class_of_test());
        CRUCIBLE_TEST_ASSERT(test_ctx(), heap.count_ticks() == before + 1);
        return block;
    }
    [[nodiscard]] bool had_the_tick() const noexcept { return heap_.count_ticks() == ticks_ + 1; }
    // Gives the live blocks back.
    void end() noexcept { release_(false); }

private:
    void release_(bool frees) noexcept {
        for (std::size_t index = 0; index < taken_; ++index)
            if ((notes_.stamps.at(block_at(index)) == 0) == frees)
                heap_.release(page_class_of_test(), notes_.blocks.at(block_at(index)));
        heap_.flush();
    }

    TestHeap& heap_;
    Notes& notes_;
    std::size_t taken_ = 0;
    std::uint64_t ticks_ = 0;
};

// One slow path makes one call of the kernel, or it waits for one.  A tick that lets a chunk of a box go makes
// the call for that box.  So its event runs no slice, and the pages of the next box keep their frames up to the
// next slice.  The heap keeps that box, so no purger can take it in between.
void tick_with_a_call_runs_no_slice(TestRunnerCtx const& test) {
    if (!has_large_slices()) return;
    for (bool const has_purger : core::FixedArray<bool, 2>{false, true}) {
        run_with_notes([has_purger](TestHeap& heap, Notes& notes) noexcept {
            TestRunnerCtx const inner = test_ctx();
            SurplusInABox boxes{heap, notes};
            SurplusInABox::run_up_to_the_tick(heap);
            CRUCIBLE_TEST_ASSERT(inner, frames_agree(notes.uses, true));
            if (!has_purger) TestPurger::close_boxes();
            heap.run_flushed_slow_path();
            CRUCIBLE_TEST_ASSERT(inner, boxes.had_the_tick() && heap.count_waiting_boxes() == 0);
            if (has_purger) CRUCIBLE_TEST_ASSERT(inner, TestPurger::serve_boxes() == alloc::BoxService::found_none);
            CRUCIBLE_TEST_ASSERT(inner, frames_agree(notes.uses, true));
            heap.run_slow_paths(2 * alloc::kPageSliceGap);
            TestPurger::serve_boxes();
            CRUCIBLE_TEST_ASSERT(inner, frames_agree(notes.uses, false));
            boxes.end();
            TestPurger::close_boxes();
        });
    }
    pass(test, "  tick_with_a_call_runs_no_slice: PASSED\n");
}

// After a tick with its own call, the take of the same slow path needs a page of the second box.  It offers the
// rest of that box to nobody, because a later take of this slow path would then wait for a call of the purger.
void take_after_a_tick_with_a_call_offers_no_box(TestRunnerCtx const& test) {
    if (!has_large_slices()) return;
    run_with_notes([](TestHeap& heap, Notes& notes) noexcept {
        TestRunnerCtx const inner = test_ctx();
        SurplusInABox boxes{heap, notes};
        SurplusInABox::run_up_to_the_tick(heap);
        alloc::AddressWord const block = SurplusInABox::take_at_the_tick(heap);
        CRUCIBLE_TEST_ASSERT(inner, heap.has_open_box() && heap.count_waiting_boxes() == 0);
        CRUCIBLE_TEST_ASSERT(inner, has_frame_at(block));
        // The next slice offers it.
        heap.run_slow_paths(2 * alloc::kPageSliceGap);
        CRUCIBLE_TEST_ASSERT(inner, heap.count_waiting_boxes() == 1);
        heap.release(page_class_of_test(), block);
        boxes.end();
        TestPurger::close_boxes();
    });
    pass(test, "  take_after_a_tick_with_a_call_offers_no_box: PASSED\n");
}

// A thread that sleeps after a task keeps no page in a box that came back.  The tick took both boxes, and the
// task boundary offers the second one again, so the purger gives its pages back while the thread sleeps.
void task_boundary_offers_a_box_that_came_back(TestRunnerCtx const& test) {
    if (!has_large_slices()) return;
    run_with_notes([](TestHeap& heap, Notes& notes) noexcept {
        TestRunnerCtx const inner = test_ctx();
        SurplusInABox boxes{heap, notes};
        SurplusInABox::run_up_to_the_tick(heap);
        heap.run_flushed_slow_path();
        CRUCIBLE_TEST_ASSERT(inner, boxes.had_the_tick() && heap.count_waiting_boxes() == 0);
        TestHeap::end_task();
        TestPurger::serve_each_box();
        CRUCIBLE_TEST_ASSERT(inner, frames_agree(notes.uses, false));
        boxes.end();
        TestPurger::close_boxes();
    });
    pass(test, "  task_boundary_offers_a_box_that_came_back: PASSED\n");
}

// The pages of the run that a take cut out of the middle of a box go back on both sides.  The run of the box
// is one free chunk behind a live block of 5 units, and a block of 8 units starts at the unit 8 of it.  With
// 47 more runs the box has no room for the part behind the cut, and that part goes back in the next step.
void take_out_of_the_middle_leaves_both_parts(TestRunnerCtx const& test) {
    if (!has_large_slices()) return;
    for (std::size_t const others : core::FixedArray<std::size_t, 2>{0, alloc::kRunsOfBox - 1}) {
        run_with_notes([others](TestHeap& heap, Notes& notes) noexcept {
            TestRunnerCtx const inner = test_ctx();
            alloc::SizeClass const whole_chunk = class_of(alloc::kSizeClassCount);
            alloc::SizeClass const five_units = class_of(alloc::kLastMediumClass + 1);
            alloc::SizeClass const eight_units = class_of(alloc::kLastMediumClass + 4);
            alloc::SizeClass const page_class = page_class_of_test();
            CRUCIBLE_TEST_ASSERT(inner,
                                 alloc::large_run_units(five_units) == 5 && alloc::large_run_units(eight_units) == 8);
            settle_beside_a_purger(heap);
            for (std::size_t index = 0; index < 2 * others; ++index) {
                notes.blocks.set(block_at(index), heap.take(page_class));
                heap.write(page_class, notes.blocks.at(block_at(index)), stamp_of(index));
            }
            alloc::AddressWord const chunk = heap.take(whole_chunk);
            heap.write(whole_chunk, chunk, stamp_of(0));
            heap.release(whole_chunk, chunk);
            heap.flush();
            alloc::AddressWord const live = heap.take(five_units);
            heap.write(five_units, live, stamp_of(1));
            heap.flush();
            for (std::size_t index = 0; index < 2 * others; index += 2)
                heap.release(page_class, notes.blocks.at(block_at(index)));
            heap.flush();
            heap.step();
            TestPurger::flip();
            TestHeap::end_task();
            std::size_t const runs =
                heap.with_run_box([](alloc::RunBox const& box) noexcept { return box.runs().size(); });
            CRUCIBLE_TEST_ASSERT(inner, live == chunk && runs == others + 1);
            alloc::AddressWord const block = heap.take(eight_units);
            heap.write(eight_units, block, stamp_of(2));
            std::uint64_t const first = TestHeap::offset_of(chunk);
            std::uint64_t const unit = alloc::kPagesPerUnit * kPageBytes;
            CRUCIBLE_TEST_ASSERT(inner, TestHeap::offset_of(block) == first + 8 * unit);
            auto const has_frame_of_unit = [first, unit](std::uint64_t rank) noexcept {
                std::uint64_t const offset = first + rank * unit;
                return ChunkFrames{offset >> alloc::kChunkShift}.has_frame(
                    alloc::ChunkPageIndex::mask(offset >> alloc::kPageShift));
            };
            TestPurger::serve_boxes();
            CRUCIBLE_TEST_ASSERT(inner, !has_frame_of_unit(5) && has_frame_of_unit(31) == (others != 0));
            // No slow path comes in between, because a give into the chunk would send the next step there too.
            TestPurger::flip();
            TestHeap::end_task();
            TestPurger::serve_boxes();
            CRUCIBLE_TEST_ASSERT(inner, !has_frame_of_unit(31));
            CRUCIBLE_TEST_ASSERT(inner, heap.holds(five_units, live, stamp_of(1)));
            CRUCIBLE_TEST_ASSERT(inner, heap.holds(eight_units, block, stamp_of(2)));
            heap.release(five_units, live);
            heap.release(eight_units, block);
            for (std::size_t index = 1; index < 2 * others; index += 2)
                heap.release(page_class, notes.blocks.at(block_at(index)));
            TestPurger::close_boxes();
        });
    }
    pass(test, "  take_out_of_the_middle_leaves_both_parts: PASSED\n");
}

// A purger that ends leaves the full box to its heap.  The next slice makes the call for it, and each
// later slice makes its own, so no slow path makes two calls.
void heap_serves_the_box_of_an_ended_purger(TestRunnerCtx const& test) {
    if (!has_large_slices()) return;
    run_with_notes([](TestHeap& heap, Notes& notes) noexcept {
        TestRunnerCtx const inner = test_ctx();
        // The step of the second case has more runs behind its full boxes.
        core::FixedArray<RunPlaces, 2> const cases{RunPlaces::each_second_page, RunPlaces::more_than_the_boxes};
        for (RunPlaces const places : cases) {
            settle_beside_a_purger(heap);
            PageRuns runs{heap, notes, places};
            fill_the_boxes(heap);
            CRUCIBLE_TEST_ASSERT(inner, heap.has_open_box() && runs.has_each_frame());
            TestPurger::close_boxes();
            CRUCIBLE_TEST_ASSERT(inner, runs.has_each_frame());
            CRUCIBLE_TEST_ASSERT(inner, runs.most_of_a_slice() == alloc::kPageSlice.runs && runs.count_left() == 0);
            runs.end();
        }
        // With no purger, the first slice of a step makes its call and fills no box.
        heap.settle_slow();
        PageRuns runs{heap, notes, RunPlaces::each_second_page};
        std::size_t const made = runs.count_left();
        fill_the_boxes(heap);
        CRUCIBLE_TEST_ASSERT(inner, runs.count_left() < made && !heap.has_open_box());
        runs.end();
    });
    pass(test, "  heap_serves_the_box_of_an_ended_purger: PASSED\n");
}

// The end of a thread leaves no page in a box.  The next owner of the heap fills the box again, also
// when the purger did not look at it in between.
void end_of_a_thread_empties_the_box(TestRunnerCtx const& test) {
    if (!has_large_slices()) return;
    for (bool const has_look : core::FixedArray<bool, 2>{false, true}) {
        core::Atomic<std::size_t> made{0};
        run_two_owners(
            [&made](TestHeap& heap, Notes& notes) noexcept {
                settle_beside_a_purger(heap);
                PageRuns const runs{heap, notes, RunPlaces::each_second_page};
                heap.step();
                made.store_release(runs.count_left());
                TestPurger::flip();
                TestHeap::end_task();
                CRUCIBLE_TEST_ASSERT(test_ctx(), heap.has_open_box() && runs.has_each_frame());
            },
            [&made, has_look](TestHeap& heap, Notes& notes) noexcept {
                TestRunnerCtx const inner = test_ctx();
                PageRuns runs{heap, notes};
                CRUCIBLE_TEST_ASSERT(inner, !heap.has_open_box());
                // The runs of both boxes went back, and then the ones of one slice.
                constexpr std::size_t kLeast = alloc::kBoxesOfHeap * alloc::kRunsOfBox + alloc::kPageSlice.runs / 2;
                CRUCIBLE_TEST_ASSERT(inner, made.load_acquire() - runs.count_left() > kLeast);
                runs.end();
                if (has_look) CRUCIBLE_TEST_ASSERT(inner, TestPurger::serve_boxes() == alloc::BoxService::found_none);
                TestPurger::flip();
                heap.settle();
                heap.flush();
                heap.step();
                heap.step();
                bring_into_the_box(heap, notes, page_class_of_test(), alloc::kPagesPerUnit);
                CRUCIBLE_TEST_ASSERT(inner, TestPurger::serve_boxes() == alloc::BoxService::served_each);
                CRUCIBLE_TEST_ASSERT(inner, frames_agree(notes.uses, false));
                TestPurger::close_boxes();
            });
    }
    pass(test, "  end_of_a_thread_empties_the_box: PASSED\n");
}

// Runs the body of a thread with a heap and the notes in a child process, which reads its page map.
template <class Body>
void run_in_child(TestRunnerCtx const& test, Body const& body) noexcept {
    auto const run = [&test, &body](::fixy::process::ForkedChild const& forked) noexcept {
        ::fixy::process::permit_own_page_map(test, forked);
        run_with_notes(body);
    };
    ::fixy::process::Child child = ::fixy::process::spawn_child(test, run).expect("the test starts a child");
    ::fixy::process::ChildReport const report =
        ::fixy::process::wait(std::move(child)).expect("the test waits for its child");
    if (!report.is_exit_with(0)) core::report(core::Sink::Err, "{}\n", report.output());
    CRUCIBLE_TEST_ASSERT(test, report.is_exit_with(0));
}

// A take of a page in a call that runs waits for its end.  The test plays the purger, which holds the call
// open for longer than the spin of the wait.  The chain still names the box, so the case is a child.
void take_waits_for_the_end_of_a_call(TestRunnerCtx const& test) {
    if (!has_large_slices()) return;
    run_in_child(test, [](TestHeap& heap, Notes& notes) noexcept {
        TestRunnerCtx const inner = test_ctx();
        settle_beside_a_purger(heap);
        bring_into_the_box(heap, notes, page_class_of_test(), alloc::kPagesPerUnit);
        alloc::AddressWord const box = heap.start_box_call();
        core::Atomic<bool> has_ended{false};
        ::fixy::BgLoadCtx const bg{::foundation::effects::testing::bg()};
        auto const joined = ::fixy::thread::run_beside(
            bg, ::fixy::thread::ThreadOptions{},
            [box, &has_ended]() noexcept {
                for (std::uint32_t turn = 0; turn < 200000; ++turn)
                    CRUCIBLE_SPIN_PAUSE;
                has_ended.store_release(true);
                RawHeap::end_box_call(::foundation::effects::testing::test(), box);
            },
            [&has_ended]() noexcept {
                // The heap of this thread, which the case holds already.
                TestHeap own{};
                static_cast<void>(own.take(page_class_of_test()));
                CRUCIBLE_TEST_ASSERT(test_ctx(), has_ended.load_acquire());
            });
        CRUCIBLE_TEST_ASSERT(inner, joined.is_ok() && !heap.has_open_box());
    });
    pass(test, "  take_waits_for_the_end_of_a_call: PASSED\n");
}

// A heap that took its boxes back makes no call while a call of the purger holds one of them, because a take of the
// same slow path could wait for that call too.  After the end of the call, it goes on.  The step has no rest, so
// no slice is due.  The case is a child, as the one before it.
void heap_makes_no_call_beside_the_call_of_its_box(TestRunnerCtx const& test) {
    if (!has_large_slices()) return;
    run_in_child(test, [](TestHeap& heap, Notes& notes) noexcept {
        TestRunnerCtx const inner = test_ctx();
        settle_beside_a_purger(heap);
        PageRuns const runs{heap, notes, RunPlaces::runs_of_the_boxes};
        fill_the_boxes(heap);
        alloc::AddressWord const box = heap.start_box_call();
        std::size_t const left = runs.count_left();
        for (std::uint32_t path = 0; path < 2 * alloc::kPathsToAnAnswer; ++path)
            heap.run_flushed_slow_path();
        // The other box came back, and the heap offers it to nobody.
        CRUCIBLE_TEST_ASSERT(inner, heap.count_waiting_boxes() == 1 && runs.count_left() == left);
        RawHeap::end_box_call(::foundation::effects::testing::test(), box);
        for (std::uint32_t path = 0; path < alloc::kPageSliceGap; ++path)
            heap.run_flushed_slow_path();
        CRUCIBLE_TEST_ASSERT(inner, !heap.has_open_box() && runs.count_left() == left - alloc::kRunsOfBox);
    });
    pass(test, "  heap_makes_no_call_beside_the_call_of_its_box: PASSED\n");
}

// The same as take_after_a_tick_with_a_call_offers_no_box, but the purger has the chunks of the tick in a call,
// so the tick waits for the end of that call.  The case is a child, as the one before it.
void take_after_a_tick_that_waits_offers_no_box(TestRunnerCtx const& test) {
    if (!has_large_slices()) return;
    run_in_child(test, [](TestHeap& heap, Notes& notes) noexcept {
        TestRunnerCtx const inner = test_ctx();
        SurplusInABox const boxes{heap, notes};
        alloc::AddressWord const box = heap.address_of_box(kFirstBox);
        core::Atomic<bool> has_started{false};
        ::fixy::BgLoadCtx const bg{::foundation::effects::testing::bg()};
        auto const joined = ::fixy::thread::run_beside(
            bg, ::fixy::thread::ThreadOptions{},
            [box, &has_started]() noexcept {
                while (!has_started.load_acquire())
                    CRUCIBLE_SPIN_PAUSE;
                for (std::uint32_t turn = 0; turn < 200000; ++turn)
                    CRUCIBLE_SPIN_PAUSE;
                RawHeap::end_box_call(::foundation::effects::testing::test(), box);
            },
            [box, &has_started]() noexcept {
                TestHeap own{};
                SurplusInABox::run_up_to_the_tick(own);
                RawHeap::start_box_call(::foundation::effects::testing::test(), box);
                has_started.store_release(true);
                static_cast<void>(SurplusInABox::take_at_the_tick(own));
                CRUCIBLE_TEST_ASSERT(test_ctx(), own.has_open_box() && own.count_waiting_boxes() == 0);
            });
        CRUCIBLE_TEST_ASSERT(inner, joined.is_ok() && boxes.had_the_tick());
    });
    pass(test, "  take_after_a_tick_that_waits_offers_no_box: PASSED\n");
}

// A thread that waits for a call takes the other box back before it waits, and it offers none of them up to its
// next slice.  So the same slow path cannot wait for a second call.  The take needs the last run of the first
// box, which is in the call, and in one form also the first run of the second box.  A later take of the slow
// path needs one more page of the second box.  The case is a child, as the one before it.
void one_wait_brings_each_box_back(TestRunnerCtx const& test, bool needs_both) {
    if (!has_large_slices()) return;
    run_in_child(test, [needs_both](TestHeap& heap, Notes& notes) noexcept {
        TestRunnerCtx const inner = test_ctx();
        settle_beside_a_purger(heap);
        PageRuns const runs{heap, notes, RunPlaces::more_than_the_boxes};
        fill_the_boxes(heap);
        CRUCIBLE_TEST_ASSERT(inner, heap.count_waiting_boxes() == alloc::kBoxesOfHeap && runs.has_each_frame());
        auto const last_run = [](alloc::RunBox const& box) noexcept {
            alloc::BoxedRun last{};
            for (alloc::BoxedRun const& run : box.runs())
                last = run;
            return last;
        };
        auto const first_run = [](alloc::RunBox const& box) noexcept {
            for (alloc::BoxedRun const& run : box.runs())
                return run;
            return alloc::BoxedRun{};
        };
        alloc::PageSpan const front = TestHeap::span_of(heap.with_run_box(last_run));
        alloc::PageSpan const back = TestHeap::span_of(heap.with_run_box(first_run, kLastBox));
        CRUCIBLE_TEST_ASSERT(inner, front.chunk == back.chunk);
        alloc::PageSpan const take{
            .chunk = front.chunk, .first = front.first, .last = needs_both ? back.last : front.last};
        alloc::AddressWord const other = heap.address_of_box(kLastBox);
        alloc::AddressWord const box = heap.start_box_call();
        ::fixy::BgLoadCtx const bg{::foundation::effects::testing::bg()};
        auto const joined = ::fixy::thread::run_beside(
            bg, ::fixy::thread::ThreadOptions{},
            [box, other]() noexcept {
                // The call ends only after the thread took the second box back.
                bool is_back = false;
                for (std::uint32_t turn = 0; turn < 100000000 && !is_back; ++turn) {
                    is_back = RawHeap::is_box_cancelled(::foundation::effects::testing::test(), other);
                    CRUCIBLE_SPIN_PAUSE;
                }
                CRUCIBLE_TEST_ASSERT(test_ctx(), is_back);
                RawHeap::end_box_call(::foundation::effects::testing::test(), box);
            },
            [take, first_run]() noexcept {
                TestHeap own{};
                own.settle_boxes(take);
                CRUCIBLE_TEST_ASSERT(test_ctx(), own.count_waiting_boxes() == 0 && own.has_open_box());
                own.settle_boxes(TestHeap::span_of(own.with_run_box(first_run, kLastBox)));
                CRUCIBLE_TEST_ASSERT(test_ctx(), own.count_waiting_boxes() == 0 && own.has_open_box());
            });
        CRUCIBLE_TEST_ASSERT(inner, joined.is_ok());
    });
    pass(test, "  one_wait_brings_each_box_back: PASSED\n");
}

// A child of a fork has no purger of its parent.  Whatever turn the box had, the child waits for no call,
// it gives the pages back itself, and a purger of the child then serves its box.  A child with no hook
// repairs at its next slow path.
void child_of_a_fork_serves_its_box(TestRunnerCtx const& test) {
    if (!has_large_slices()) return;
    core::FixedArray<alloc::BoxTurn, 4> const turns{alloc::BoxTurn::full, alloc::BoxTurn::read, alloc::BoxTurn::busy,
                                                    alloc::BoxTurn::done};
    for (alloc::BoxTurn const turn : turns) {
        run_in_child(test, [turn](TestHeap& heap, Notes& notes) noexcept {
            TestRunnerCtx const inner = test_ctx();
            settle_beside_a_purger(heap);
            constexpr std::size_t kCount = 4 * std::size_t{alloc::kPagesPerUnit};
            bring_into_the_box(heap, notes, page_class_of_test(), kCount);
            heap.with_run_box([turn](alloc::RunBox& box) noexcept {
                if (turn != alloc::BoxTurn::full) static_cast<void>(box.state().start_read());
                if (turn == alloc::BoxTurn::busy || turn == alloc::BoxTurn::done) box.state().start_call();
                if (turn == alloc::BoxTurn::done) box.state().end_call();
            });
            RootTesting::wipe_canary(::foundation::effects::testing::test());
            // A purger of the child touches no box of the parent before the repair.
            CRUCIBLE_TEST_ASSERT(inner, TestPurger::serve_boxes() == alloc::BoxService::found_none);
            alloc::AddressWord const block = heap.take(page_class_of_test());
            heap.write(page_class_of_test(), block, stamp_of(kCount));
            heap.run_slow_paths(2 * alloc::kPageSliceGap);
            CRUCIBLE_TEST_ASSERT(inner, !heap.has_open_box());
            CRUCIBLE_TEST_ASSERT(inner, heap.holds(page_class_of_test(), block, stamp_of(kCount)));
            CRUCIBLE_TEST_ASSERT(inner, !has_frame_at(notes.blocks.at(block_at(kCount - 1))));
            heap.release(page_class_of_test(), block);
            settle_beside_a_purger(heap);
            bring_into_the_box(heap, notes, page_class_of_test(), kCount);
            CRUCIBLE_TEST_ASSERT(inner, TestPurger::serve_boxes() == alloc::BoxService::served_each);
            CRUCIBLE_TEST_ASSERT(inner, frames_agree(notes.uses, false));
        });
    }
    pass(test, "  child_of_a_fork_serves_its_box: PASSED\n");
}

// A phase that some threads reach together.  The last one runs body before the others go on.
class Meeting final {
public:
    explicit Meeting(std::uint32_t threads) noexcept : threads_{threads} {}
    Meeting(Meeting const&) = delete("the threads of a case meet at one object");
    Meeting& operator=(Meeting const&) = delete("the threads of a case meet at one object");

    template <class Body>
    void arrive(Body const& body) noexcept {
        std::uint32_t const phase = phase_.load_acquire();
        if (arrived_.fetch_add_acq_rel(1) + 1 != threads_) {
            while (phase_.load_acquire() == phase)
                CRUCIBLE_SPIN_PAUSE;
            return;
        }
        body();
        arrived_.store_release(0);
        phase_.store_release(phase + 1);
    }

private:
    std::uint32_t const threads_;
    core::Atomic<std::uint32_t> arrived_{0};
    core::Atomic<std::uint32_t> phase_{0};
};

// What comes after a call that had no room for the box of one heap.
enum class AfterTheCall : std::uint8_t {
    // The next look of the purger.
    next_look,
    // The end of the purger, so the heap of that box makes the call.
    end_of_purger,
    // A fork of the thread of that heap.  No purger of the child touches the box of the parent.
    fork,
};

// The heap whose box waits for the purger forks, and the child takes and writes a chunk that lies in the box.
void take_in_a_child(TestHeap& heap) noexcept {
    bool const is_waiting = heap.with_run_box([](alloc::RunBox& box) noexcept {
        return box.has_runs() && box.state().waits_for_purger(alloc::RepairCount{alloc::alloc_root_.repairs()});
    });
    if (!is_waiting) return;
    TestRunnerCtx const outer = test_ctx();
    auto const run = [&heap]() noexcept {
        TestRunnerCtx const inner = test_ctx();
        CRUCIBLE_TEST_ASSERT(inner, TestPurger::serve_boxes() == alloc::BoxService::found_none);
        alloc::AddressWord const block = heap.take(class_of(alloc::kSizeClassCount));
        heap.write(class_of(alloc::kSizeClassCount), block, stamp_of(0));
        heap.run_slow_paths(2 * alloc::kPageSliceGap);
        TestPurger::serve_boxes();
        CRUCIBLE_TEST_ASSERT(inner, heap.holds(class_of(alloc::kSizeClassCount), block, stamp_of(0)));
    };
    ::fixy::process::ChildReport const report =
        ::fixy::process::wait(::fixy::process::spawn_child(outer, run).expect("the case starts a child"))
            .expect("the case waits for its child");
    CRUCIBLE_TEST_ASSERT(outer, report.is_exit_with(0));
}

// One call has room for the boxes of two heaps with 8 MiB each.  The box of the third heap waits for the
// next look, with no other push and no page less.  It is lost neither at the end of the purger nor in a child
// of a fork.
void one_call_takes_two_full_boxes(TestRunnerCtx const& test, AfterTheCall after) {
    if (!has_large_slices()) return;
    static constexpr std::uint32_t kOwners = 3;
    static constexpr std::size_t kPagesOfBox = alloc::kBoxCallPages / 2;
    Meeting meeting{kOwners};
    core::Atomic<std::size_t> chunks_left{0};
    auto const make_owner = [&meeting, &chunks_left, after]() noexcept {
        return [&meeting, &chunks_left, after]() noexcept {
            core::Box<Notes> notes = core::mint_box<Notes>(::foundation::effects::testing::test().alloc);
            notes = core::with_mut(std::move(notes), [&meeting, &chunks_left, after](Notes& held) noexcept {
                TestRunnerCtx const inner = test_ctx();
                constexpr std::size_t kChunks = kPagesOfBox / alloc::kPagesPerChunk;
                TestHeap heap{};
                auto const flip = []() noexcept { TestPurger::flip(); };
                // The second look that finds a flip makes the heap slow.
                for (std::size_t look = 0; look < 2; ++look) {
                    meeting.arrive(flip);
                    TestHeap::end_task();
                }
                heap.flush();
                heap.step();
                heap.step();
                take_write_and_release(heap, held, class_of(alloc::kSizeClassCount), kChunks);
                heap.step();
                meeting.arrive([]() noexcept {
                    TestPurger::serve_boxes();
                    TestPurger::flip();
                });
                TestHeap::end_task();
                CRUCIBLE_TEST_ASSERT(inner, heap.has_open_box() && frames_agree(held.uses, true));
                auto const count_chunks = [&meeting, &chunks_left, &held]() noexcept {
                    static_cast<void>(chunks_left.fetch_add_acq_rel(count_used_frames(held.uses)));
                    meeting.arrive([]() noexcept {});
                };
                meeting.arrive([&inner]() noexcept {
                    CRUCIBLE_TEST_ASSERT(inner, TestPurger::serve_boxes() == alloc::BoxService::has_rest);
                });
                count_chunks();
                CRUCIBLE_TEST_ASSERT(inner, chunks_left.load_acquire() == kPagesOfBox);
                if (after == AfterTheCall::fork) take_in_a_child(heap);
                meeting.arrive([&inner, &chunks_left, after]() noexcept {
                    chunks_left.store_release(0);
                    if (after == AfterTheCall::end_of_purger) return TestPurger::close_boxes();
                    CRUCIBLE_TEST_ASSERT(inner, TestPurger::serve_boxes() == alloc::BoxService::served_each);
                });
                if (after == AfterTheCall::end_of_purger) heap.run_slow_paths(2 * alloc::kPageSliceGap);
                count_chunks();
                CRUCIBLE_TEST_ASSERT(inner, chunks_left.load_acquire() == 0);
                meeting.arrive([]() noexcept { TestPurger::close_boxes(); });
            });
        };
    };
    ::fixy::BgLoadCtx const bg{::foundation::effects::testing::bg()};
    auto const joined =
        ::fixy::thread::run_joined(bg, ::fixy::thread::ThreadOptions{}, make_owner(), make_owner(), make_owner());
    CRUCIBLE_TEST_ASSERT(test, joined.is_ok());
    pass(test, "  one_call_takes_two_full_boxes: PASSED\n");
}

// The heap reads the answer of each box for the runs of that box.  Here the kernel refused the first run of the
// second box alone, so its page keeps its frame and goes back in a later step.
void heap_reads_the_answer_of_each_box(TestRunnerCtx const& test) {
    if (!has_large_slices()) return;
    run_with_notes([](TestHeap& heap, Notes& notes) noexcept {
        TestRunnerCtx const inner = test_ctx();
        settle_beside_a_purger(heap);
        PageRuns runs{heap, notes, RunPlaces::runs_of_the_boxes};
        fill_the_boxes(heap);
        CRUCIBLE_TEST_ASSERT(inner, heap.count_waiting_boxes() == alloc::kBoxesOfHeap);
        // The answer of the call before.  The next call writes its own answer over it.
        alloc::RefusedRuns first_run{};
        first_run.set(core::Index<alloc::kMaxFreeRuns>::mask(0));
        auto const refuse_the_first = [first_run](alloc::RunBox& box) noexcept { box.set_refused(first_run); };
        heap.with_run_box(refuse_the_first, kLastBox);
        TestPurger::serve_each_box();
        auto const has_refused = [](alloc::RunBox const& box) noexcept {
            return box.refused().test(core::Index<alloc::kMaxFreeRuns>::mask(0));
        };
        CRUCIBLE_TEST_ASSERT(inner, runs.count_left() == 0 && !heap.with_run_box(has_refused, kLastBox));
        heap.with_run_box(refuse_the_first, kLastBox);
        std::uint64_t const page = heap.with_run_box(
            [](alloc::RunBox const& box) noexcept {
                for (alloc::BoxedRun const& run : box.runs())
                    return (std::uint64_t{run.chunk().raw()} << alloc::kChunkShift)
                         + (std::uint64_t{run.first().raw()} << alloc::kPageShift);
                return std::uint64_t{0};
            },
            kLastBox);
        alloc::AddressWord const refused{window_base() + page};
        heap.give_frame(refused);
        CRUCIBLE_TEST_ASSERT(inner, has_frame_at(refused));
        heap.run_slow_paths(2 * alloc::kPageSliceGap);
        CRUCIBLE_TEST_ASSERT(inner, !heap.has_open_box());
        heap.step();
        heap.step();
        CRUCIBLE_TEST_ASSERT(inner, !has_frame_at(refused));
        TestPurger::close_boxes();
        runs.end();
    });
    pass(test, "  heap_reads_the_answer_of_each_box: PASSED\n");
}

// One call takes the boxes of two heaps, and the kernel refuses each run of one page.  The runs of the one
// heap have one page each and those of the other have two, so each box gets the answer for its own runs.
void each_box_of_a_call_gets_its_answer(TestRunnerCtx const& test) {
    if (!has_large_slices()) return;
    using Runs = RunsOfTwoSizes;
    Meeting meeting{2};
    core::Atomic<std::uint32_t> filters{0};
    auto const make_owner = [&meeting, &filters](bool frees_lone_pages) noexcept {
        return [&meeting, &filters, frees_lone_pages]() noexcept {
            core::Box<Notes> notes = core::mint_box<Notes>(::foundation::effects::testing::test().alloc);
            notes = core::with_mut(std::move(notes), [&meeting, &filters, frees_lone_pages](Notes& own) noexcept {
                TestRunnerCtx const inner = test_ctx();
                alloc::SizeClass const page_class = page_class_of_test();
                TestHeap heap{};
                auto const flip = []() noexcept { TestPurger::flip(); };
                // The second look that finds a flip makes the heap slow.
                for (std::size_t look = 0; look < 2; ++look) {
                    meeting.arrive(flip);
                    TestHeap::end_task();
                }
                heap.flush();
                heap.step();
                heap.step();
                for (std::size_t index = 0; index < Runs::kBlocks; ++index) {
                    own.blocks.set(block_at(index), heap.take(page_class));
                    heap.write(page_class, own.blocks.at(block_at(index)), stamp_of(index));
                }
                auto const is_freed = [frees_lone_pages](alloc::AddressWord block) noexcept {
                    return !Runs::is_live(block) && Runs::is_alone(block) == frees_lone_pages;
                };
                Runs::visit_blocks(own, [&heap, &is_freed, page_class](std::size_t, alloc::AddressWord block) noexcept {
                    if (is_freed(block)) heap.release(page_class, block);
                });
                heap.flush();
                heap.step();
                meeting.arrive([]() noexcept {
                    TestPurger::serve_boxes();
                    TestPurger::flip();
                });
                TestHeap::end_task();
                CRUCIBLE_TEST_ASSERT(inner, heap.has_open_box());
                if (::crucible::test::refuse_ranges_of(kPageBytes)) static_cast<void>(filters.fetch_add_acq_rel(1));
                meeting.arrive([&inner]() noexcept {
                    CRUCIBLE_TEST_ASSERT(inner, TestPurger::serve_boxes() == alloc::BoxService::served_each);
                });
                if (filters.load_acquire() == 2) {
                    heap.with_run_box([&inner](alloc::RunBox const& box) noexcept {
                        std::size_t rank = 0;
                        for (alloc::BoxedRun const& run : box.runs()) {
                            bool const is_refused = box.refused().test(core::Index<alloc::kMaxFreeRuns>::mask(rank));
                            CRUCIBLE_TEST_ASSERT(inner, is_refused == (run.count() == 1));
                            ++rank;
                        }
                    });
                }
                meeting.arrive([]() noexcept { TestPurger::close_boxes(); });
                Runs::visit_blocks(
                    own, [&heap, &is_freed, page_class](std::size_t index, alloc::AddressWord block) noexcept {
                        if (is_freed(block)) return;
                        CRUCIBLE_TEST_ASSERT(test_ctx(), heap.holds(page_class, block, stamp_of(index)));
                        heap.release(page_class, block);
                    });
            });
        };
    };
    ::fixy::BgLoadCtx const bg{::foundation::effects::testing::bg()};
    auto const joined =
        ::fixy::thread::run_joined(bg, ::fixy::thread::ThreadOptions{}, make_owner(false), make_owner(true));
    CRUCIBLE_TEST_ASSERT(test, joined.is_ok());
    if (filters.load_acquire() != 2) {
        core::report(core::Sink::Err, "[skipped] the host refuses a filter of the system calls of a thread\n");
        return;
    }
    pass(test, "  each_box_of_a_call_gets_its_answer: PASSED\n");
}

// Two heaps run the order beside a purger that flips and looks at the boxes with no pause.  Each block keeps
// its bytes, and the tsan preset sees each access of the box.
void heaps_beside_a_purger_keep_their_bytes(TestRunnerCtx const& test) {
    static constexpr std::uint32_t kOwners = 2;
    core::Atomic<std::uint32_t> ended{0};
    auto const make_owner = [&ended]() noexcept {
        return [&ended]() noexcept {
            core::Box<Notes> notes = core::mint_box<Notes>(::foundation::effects::testing::test().alloc);
            notes = core::with_mut(std::move(notes), [](Notes& held) noexcept {
                TestHeap heap{};
                for (std::size_t round = 0; round < 4; ++round)
                    static_cast<void>(run_sequence(heap, held, SequenceSteps{}));
            });
            static_cast<void>(ended.fetch_add_acq_rel(1));
        };
    };
    ::fixy::BgLoadCtx const bg{::foundation::effects::testing::bg()};
    auto const joined = ::fixy::thread::run_joined(bg, ::fixy::thread::ThreadOptions{}, make_owner(), make_owner(),
                                                   [&ended]() noexcept {
                                                       while (ended.load_acquire() != kOwners) {
                                                           TestPurger::flip();
                                                           for (std::size_t look = 0; look < 16; ++look)
                                                               TestPurger::serve_boxes();
                                                       }
                                                       TestPurger::close_boxes();
                                                   });
    CRUCIBLE_TEST_ASSERT(test, joined.is_ok());
    pass(test, "  heaps_beside_a_purger_keep_their_bytes: PASSED\n");
}

// The time of the cases with a rate, in nanoseconds.  Only the case moves it, so each run is the same.
constinit core::Atomic<std::uint64_t> planted_nanoseconds{std::uint64_t{1} << 40};
constexpr std::uint64_t kSecond = 1000000000;

[[nodiscard]] os::KernelTimespec planted_time() noexcept {
    std::uint64_t const now = planted_nanoseconds.load_acquire();
    return os::KernelTimespec{core::narrow<std::int64_t>(now / kSecond).expect("a small time"),
                              core::narrow<std::int64_t>(now % kSecond).expect("a small time")};
}

// The purger of the process, which flips the epoch and serves the boxes at the times that it asks for.
class PurgerOfProcess final {
public:
    PurgerOfProcess() noexcept { run_step(); }

    // The time from now to the next step.
    [[nodiscard]] std::uint64_t time_to_next() noexcept { return purger_->time_to_next_step(read_now_()).raw(); }
    // One call of the purger.  It is true when the call flipped the epoch.
    bool run_step() noexcept {
        bool has_flipped = false;
        for (alloc::PurgeStep const& step : purger_->purge(test_ctx(), read_now_()))
            has_flipped = step.progress == alloc::PurgeProgress::flipped;
        return has_flipped;
    }
    // Lets so many nanoseconds pass, with each call of the purger that is due in them.
    void pass_time(std::uint64_t nanoseconds) noexcept {
        std::uint64_t const end = planted_nanoseconds.load_acquire() + nanoseconds;
        for (;;) {
            std::uint64_t const next = planted_nanoseconds.load_acquire() + time_to_next();
            planted_nanoseconds.store_release(core::min(next, end));
            if (next > end) return;
            run_step();
        }
    }
    // Lets the time pass up to the next flip, with each call of the purger that is due before it.  It is true
    // when the purger then looks at the boxes before its next step.
    [[nodiscard]] bool looks_after_the_next_flip() noexcept {
        for (;;) {
            static_cast<void>(planted_nanoseconds.fetch_add_acq_rel(time_to_next()));
            if (run_step()) return time_to_next() < ::fixy::pages::kHostChunkDecay.raw();
        }
    }

private:
    [[nodiscard]] ::fixy::pages::MonotonicReading read_now_() const noexcept {
        return reader_
            .read(::foundation::effects::extract_bare_from_ctx<::foundation::effects::Effect::Nondet>(test_ctx()))
            .expect("the planted clock reads");
    }

    ::fixy::time::ClockReader<::fixy::ClockSource_v::Monotonic> const reader_{
        ::fixy::time::mint_clock_reader<::fixy::ClockSource_v::Monotonic>(test_ctx())};
    core::Box<::fixy::pages::HostChunkPurger> purger_{
        ::fixy::pages::mint_host_chunk_purger(test_ctx(), ::fixy::pages::kHostChunkDecay)
            .expect("the process of the test has no other purger")};
};

// The flips of that purger alone.  Nobody serves the boxes, so the heap makes its own calls.
class FlipsAlone final {
public:
    [[nodiscard]] std::uint64_t time_to_next() const noexcept {
        return next_flip_ - planted_nanoseconds.load_acquire();
    }
    void run_step() noexcept {
        TestPurger::flip();
        next_flip_ += ::fixy::pages::kHostChunkDecay.raw();
    }

private:
    std::uint64_t next_flip_ = planted_nanoseconds.load_acquire() + ::fixy::pages::kHostChunkDecay.raw();
};

// After a flip, the purger looks at the boxes when a page of a heap is due, and else it sleeps up to its next
// step.  A page that a slice meets before the first runs of its boxes counts too.
void purger_looks_after_a_flip_only_for_a_due_page(TestRunnerCtx const& test) {
    if (!has_large_slices()) return;
    core::Option<os::VdsoClockFunction> const before =
        ::fixy::time::plant_clock(test, core::some(&::fixy::time::read_planted_clock<&planted_time>));
    run_with_notes([](TestHeap& heap, Notes& notes) noexcept {
        TestRunnerCtx const inner = test_ctx();
        heap.settle_slow();
        heap.keep_the_small_pages();
        PurgerOfProcess purger{};
        auto const run_period = [&heap, &purger]() noexcept {
            bool const has_look = purger.looks_after_the_next_flip();
            TestHeap::end_task();
            heap.run_slow_paths(2 * alloc::kPageSliceGap);
            return has_look;
        };
        // After some steps, a step finds no page for the first time.
        auto const run_quiet_periods = [&inner, &run_period]() noexcept {
            for (std::size_t period = 0; period < 4; ++period)
                static_cast<void>(run_period());
            for (std::size_t period = 0; period < 3; ++period)
                CRUCIBLE_TEST_ASSERT(inner, !run_period());
        };
        run_quiet_periods();
        PageRuns runs{heap, notes, RunPlaces::runs_of_one_box};
        // The step of this period finds each free page for the first time.
        static_cast<void>(run_period());
        // The pages are due now.  The first live block goes back, so the next slice finds one more page for the
        // first time, before the runs of its boxes.
        heap.release(page_class_of_test(), notes.blocks.at(block_at(0)));
        notes.stamps.set(block_at(0), 0);
        heap.flush();
        CRUCIBLE_TEST_ASSERT(inner, run_period());
        CRUCIBLE_TEST_ASSERT(inner, run_period() && runs.count_left() == 1);
        run_quiet_periods();
        CRUCIBLE_TEST_ASSERT(inner, runs.count_left() == 0);
        heap.release_kept();
        runs.end();
    });
    static_cast<void>(::fixy::time::plant_clock(test, before));
    pass(test, "  purger_looks_after_a_flip_only_for_a_due_page: PASSED\n");
}

// A step with more runs than the boxes take goes on after a flip.  A page that it finds then for the first time
// goes back soon after the next flip, and it does not wait for the step of the purger after that one.
void late_page_of_a_long_step_waits_for_one_flip(TestRunnerCtx const& test) {
    if (!has_large_slices()) return;
    core::Option<os::VdsoClockFunction> const before =
        ::fixy::time::plant_clock(test, core::some(&::fixy::time::read_planted_clock<&planted_time>));
    run_with_notes([](TestHeap& heap, Notes& notes) noexcept {
        TestRunnerCtx const inner = test_ctx();
        heap.settle_slow();
        heap.keep_the_small_pages();
        PageRuns runs{heap, notes, RunPlaces::more_than_the_boxes};
        PurgerOfProcess purger{};
        auto const run_heap = [&heap]() noexcept {
            TestHeap::end_task();
            heap.run_slow_paths(2 * alloc::kPageSliceGap);
        };
        // The first period finds each page, and the runs need three fills of the boxes.
        for (std::size_t period = 0; period < 3; ++period) {
            static_cast<void>(purger.looks_after_the_next_flip());
            run_heap();
        }
        CRUCIBLE_TEST_ASSERT(inner, heap.count_waiting_boxes() == alloc::kBoxesOfHeap);
        static_cast<void>(purger.looks_after_the_next_flip());
        // The last live block of the case lies behind the cursor of the step.
        core::Index<kMostBlocks> const last = block_at(count_blocks_of(RunPlaces::more_than_the_boxes) - 2);
        heap.release(page_class_of_test(), notes.blocks.at(last));
        notes.stamps.set(last, 0);
        heap.flush();
        run_heap();
        CRUCIBLE_TEST_ASSERT(inner, purger.looks_after_the_next_flip() && runs.count_left() == 1);
        run_heap();
        purger.pass_time(2 * ::fixy::pages::kBoxWait.raw());
        CRUCIBLE_TEST_ASSERT(inner, runs.count_left() == 0);
        heap.release_kept();
        runs.end();
    });
    static_cast<void>(::fixy::time::plant_clock(test, before));
    pass(test, "  late_page_of_a_long_step_waits_for_one_flip: PASSED\n");
}

// The time from a release of each second page of 32 MiB until none of these pages has a frame, for a heap
// with so many slow paths in a second.  A look of the test comes each 10 ms.  Only a step of the purger and a slow path
// can take a frame, so a look with none of them since the last one reads nothing.  A step goes over the pages in the
// order of their addresses, so a look reads the page map of the last page first.
template <class Purger>
[[nodiscard]] std::uint64_t time_until_back(std::uint64_t paths_in_a_second) noexcept {
    core::Atomic<std::uint64_t> taken{0};
    run_with_notes([&taken, paths_in_a_second](TestHeap& heap, Notes& notes) noexcept {
        constexpr std::uint64_t kLook = kSecond / 100;
        heap.settle_slow();
        PageRuns runs{heap, notes, RunPlaces::each_second_page_of_32_mib};
        alloc::AddressWord const last = notes.blocks.at(block_at(kMostBlocks - 1));
        Purger purger{};
        std::uint64_t const start = planted_nanoseconds.load_acquire();
        std::uint64_t next_path = start;
        std::uint64_t next_look = start;
        bool has_event = true;
        while (!has_event || has_frame_at(last) || runs.count_left() != 0) {
            has_event = false;
            // The purger and the heap run at their own times up to the next look of the test.
            next_look += kLook;
            for (;;) {
                std::uint64_t const now = planted_nanoseconds.load_acquire();
                std::uint64_t const next = core::min(core::min(now + purger.time_to_next(), next_path), next_look);
                planted_nanoseconds.store_release(next);
                if (purger.time_to_next() == 0) {
                    purger.run_step();
                    has_event = true;
                }
                if (next == next_path) {
                    heap.run_flushed_slow_path();
                    next_path += kSecond / paths_in_a_second;
                    has_event = true;
                }
                if (next == next_look) break;
            }
        }
        taken.store_release(planted_nanoseconds.load_acquire() - start);
        runs.end();
    });
    return taken.load_acquire();
}

// Beside the purger of the process, no page of a slow heap stays longer than with own calls of the heap.  With few
// slow paths, the page step of the heap goes on over some flips, and the purger must look at the boxes after
// each of them.  With 2,000 slow paths a second, the heap has almost kBusyHeapPaths in a period.  It has one slice
// each 2 ms, and the purger must look between two slices.
void pages_go_back_as_soon_as_with_own_calls(TestRunnerCtx const& test) {
    if (!has_large_slices()) return;
    core::Option<os::VdsoClockFunction> const before =
        ::fixy::time::plant_clock(test, core::some(&::fixy::time::read_planted_clock<&planted_time>));
    for (std::uint64_t const rate : core::FixedArray<std::uint64_t, 3>{2000, 100, 10}) {
        std::uint64_t const with_own_calls = time_until_back<FlipsAlone>(rate);
        std::uint64_t const with_boxes = time_until_back<PurgerOfProcess>(rate);
        pass(test, "    {} slow paths a second: {} ms with own calls, {} ms with the boxes\n", rate,
             with_own_calls / 1000000, with_boxes / 1000000);
        CRUCIBLE_TEST_ASSERT(test, with_boxes <= with_own_calls);
    }
    static_cast<void>(::fixy::time::plant_clock(test, before));
    pass(test, "  pages_go_back_as_soon_as_with_own_calls: PASSED\n");
}

// The steps of a heap.  The first case wants the chunk 0, and it gives that one chunk back.
// Then come the addresses.  Each heap of that case takes its chunks in the order of their
// addresses: from the fresh window, or from the one batch of the heap before it.  The chunks
// of a different case could break that order.
void test_steps(TestRunnerCtx const& test) {
    rest_in_the_first_chunk_goes_on(test);
    steps_change_no_address(test);
    free_pages_of_each_class_go_back(test);
    live_page_between_free_ones_stays(test);
    used_page_waits_one_more_step(test);
    full_slab_forgets_its_pages(test);
    refused_page_goes_back_later(test);
    refused_list_in_a_chunk_waits_one_step_more(test);
    refused_run_of_a_list_goes_back_later(test, PageReturn::by_owner);
    refused_run_of_a_list_goes_back_later(test, PageReturn::by_purger);
    slices_of_a_step_give_one_run_each(test);
    step_walks_only_chunks_with_a_give(test);
    stop_in_a_chunk_keeps_a_fresh_page(test);
    flip_inside_a_step_starts_the_next_one(test);
    step_gives_whole_pages_of_the_host(test);
    use_of_a_part_counts_for_the_host_page(test);
    tick_steps_one_time_for_each_flip(test);
    flip_of_the_source_alone_starts_no_step(test);
    end_of_a_task_starts_a_step(test);
    first_slow_path_after_a_flip_starts_a_step(test);
    slice_holds_its_bound_of_pages(test);
    slow_path_runs_one_slice(test);
    busy_heap_runs_smaller_slices(test);
    first_look_of_a_thread_runs_a_small_slice(test);
    end_of_a_thread_runs_a_large_slice(test);
    short_threads_give_the_free_pages_back(test);
    tick_gives_the_surplus_chunks_back(test);
    frames_of_the_last_owner_go_back(test);
    open_scope_keeps_its_heap_over_a_step(test);
    ended_phase_goes_back_in_three_flips(test);
    heaps_give_pages_of_one_extent_back(test);
}

// The boxes of a heap beside a purger.
void test_boxes(TestRunnerCtx const& test) {
    purger_gives_the_runs_of_the_boxes_back(test);
    one_free_box_takes_the_next_runs(test);
    no_page_lies_in_two_boxes(test);
    look_tells_of_each_of_its_boxes(test);
    answer_starts_the_wait_again(test);
    takes_of_each_page_empty_the_box(test);
    takes_of_each_page_empty_both_boxes(test);
    take_settles_the_box(test);
    used_page_of_the_box_waits_one_more_step(test);
    box_holds_the_pages_of_one_call(test);
    chunk_leaves_the_box_before_the_heap(test);
    one_tick_lets_the_chunks_of_some_boxes_go(test);
    tick_with_a_call_runs_no_slice(test);
    take_after_a_tick_with_a_call_offers_no_box(test);
    task_boundary_offers_a_box_that_came_back(test);
    take_out_of_the_middle_leaves_both_parts(test);
    heap_serves_the_box_of_an_ended_purger(test);
    end_of_a_thread_empties_the_box(test);
    take_waits_for_the_end_of_a_call(test);
    heap_makes_no_call_beside_the_call_of_its_box(test);
    take_after_a_tick_that_waits_offers_no_box(test);
    one_wait_brings_each_box_back(test, false);
    one_wait_brings_each_box_back(test, true);
    child_of_a_fork_serves_its_box(test);
    one_call_takes_two_full_boxes(test, AfterTheCall::next_look);
    one_call_takes_two_full_boxes(test, AfterTheCall::end_of_purger);
    one_call_takes_two_full_boxes(test, AfterTheCall::fork);
    heap_reads_the_answer_of_each_box(test);
    each_box_of_a_call_gets_its_answer(test);
    heaps_beside_a_purger_keep_their_bytes(test);
}

// The pace of a heap and of its purger: who makes the calls, and how soon the pages go back.
void test_paces(TestRunnerCtx const& test) {
    busy_heap_beside_a_purger_makes_its_own_calls(test);
    heap_with_no_answer_makes_its_own_calls(test);
    burst_before_a_sleep_gives_the_pages_back(test);
    purger_looks_after_a_flip_only_for_a_due_page(test);
    late_page_of_a_long_step_waits_for_one_flip(test);
    pages_go_back_as_soon_as_with_own_calls(test);
    slices_with_no_call_for_ranges_have_few_runs(test);
}

}  // namespace

int main() {
    TestRunnerCtx const test = test_ctx();
    ::crucible::test::TestPart part{};
    if (part.runs("steps")) test_steps(test);
    if (part.runs("boxes")) test_boxes(test);
    if (part.runs("paces")) test_paces(test);
    part.expect_some();
    pass(test, "test_alloc_page_return: PASSED\n");
    return 0;
}
