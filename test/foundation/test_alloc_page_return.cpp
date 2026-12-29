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
//     back.  When the kernel refuses some runs of a list, two later steps give these runs
//     back and ask for no other one.  The same holds for a list that is full in the middle of
//     a chunk.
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
//     task starts the step too.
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
#include <foundation/alloc/Root.h>
#include <foundation/alloc/Window.h>
#include <foundation/heap/HeapScope.h>
#include <foundation/heap/RawHeap.h>
#include <foundation/heap/RootTesting.h>

#include <fixy/Core.h>
#include <fixy/Ctx.h>
#include <fixy/check/Check.h>
#include <fixy/os/ChunkSourceTesting.h>
#include <fixy/os/Fs.h>
#include <fixy/os/Pages.h>
#include <fixy/os/Path.h>
#include <fixy/os/Sched.h>
#include <fixy/os/ThreadTasks.h>
#include <foundation/algebra/lattices/AffinityLattice.h>
#include <foundation/core/Compare.h>
#include <foundation/core/Philox.h>
#include <foundation/core/Report.h>
#include <foundation/effects/Effect.h>
#include <foundation/os/Errno.h>
#include <foundation/os/PageSource.h>

#include "../door_keys.h"
#include "../filtered_call.h"
#include "../scratch_dir.h"
#include "test_purger.h"
#include "this_cpu.h"

#include <cstddef>
#include <cstdint>
#include <utility>

namespace {

namespace alloc = ::foundation::alloc;
namespace core = ::foundation::core;
namespace fs = ::fixy::fs;
namespace os = ::foundation::os;

using ::fixy::TestRunnerCtx;
using ::fixy::check::pass;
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

// The frames of the pages of one chunk: the entries of /proc/self/pagemap.  An
// entry has 8 bytes, and its bits 63 and 62 say present and in the swap, so both
// lie in its last byte.
class ChunkFrames final {
public:
    explicit ChunkFrames(std::uint64_t chunk) noexcept {
        TestRunnerCtx const test = test_ctx();
        fs::RootHandle<fs::read_root_rights> const proc =
            ::crucible::test::open_planned_root<fs::read_root_rights>(
                test, ::fixy::sanitize_absolute_path(
                          ::fixy::mint_tagged<::fixy::tags::source::External>(::fixy::TextView{"/proc"}))
                          .expect("the path /proc is an absolute path"))
                .expect("the host mounts the proc file system");
        fs::FileOf<fs::read_only> const pagemap = fs::mint_file_at<fs::read_only>(test, proc.ref(), "self/pagemap")
                                                      .expect("a process opens its own page map")
                                                      .consume();
        std::uint64_t const first_page = (window_base() + (chunk << alloc::kChunkShift)) >> alloc::kPageShift;
        auto [read, entries] = ::fixy::build_fixed_array<std::byte, kEntryBytes * alloc::kPagesPerChunk>(
            [&test, &pagemap, first_page](auto run) noexcept {
                return fs::read_full_at(test, pagemap.ref(), std::move(run),
                                        fs::FileOffset{core::narrow<std::int64_t>(first_page * kEntryBytes)
                                                           .expect("the page map has fewer than 2^63 bytes")});
            });
        CRUCIBLE_TEST_ASSERT(test, std::move(read).value_or(0) == kEntryBytes * alloc::kPagesPerChunk);
        entries_ = entries;
    }

    [[nodiscard]] bool has_frame(alloc::ChunkPageIndex page) const noexcept {
        auto const last = EntryByte::check(page.raw() * kEntryBytes + kEntryBytes - 1).expect("a page of the chunk");
        return (static_cast<std::uint8_t>(entries_.at(last)) & 0xC0U) != 0;
    }

private:
    static constexpr std::size_t kEntryBytes = 8;
    using EntryByte = core::Index<kEntryBytes * alloc::kPagesPerChunk>;

    core::FixedArray<std::byte, kEntryBytes * alloc::kPagesPerChunk> entries_{};
};

// The slow paths of a whole step of a heap of a test: a tick, and a slice for each
// of at most 64 runs.
constexpr std::uint64_t kStepSlowPaths = alloc::kHeapTickPeriod + 64 * alloc::kPageSliceGap;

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

    // Takes and releases blocks of the smallest class until the heap counted count
    // more slow paths.  The last releases add at most some more.
    void run_slow_paths(std::uint64_t count) noexcept {
        alloc::SizeClass const smallest = class_of(1);
        std::uint64_t const target = heap_.ticks().word() + count;
        core::FixedArray<alloc::AddressWord, kSlowPathBlocks> taken{};
        while (heap_.ticks().word() < target) {
            for (core::Index<kSlowPathBlocks> const index : core::IndexRange<kSlowPathBlocks>{}) {
                taken.set(index, take(smallest));
            }
            for (core::Index<kSlowPathBlocks> const index : core::IndexRange<kSlowPathBlocks>{}) {
                release(smallest, taken.at(index));
            }
        }
    }
    // Takes blocks of the smallest class until the heap counted one more slow path.  The heap
    // keeps them, because their release could be a second slow path.
    void run_one_slow_path() noexcept {
        std::uint64_t const before = heap_.ticks().word();
        while (heap_.ticks().word() == before)
            static_cast<void>(kept_.append(take(class_of(1))).expect("few slow paths empty few bins"));
    }
    void release_kept() noexcept {
        while (kept_.size() != 0)
            release(class_of(1), kept_.take_last().expect("the list holds a block"));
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
    // Runs one slow path, and leaves one block in the bins of the heap.  A take from an empty bin is
    // one slow path, and the release after it finds room in the bin.
    void run_flushed_slow_path() noexcept {
        std::uint64_t const before = heap_.ticks().word();
        heap_.flush_bins();
        release(class_of(1), take(class_of(1)));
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
        return counts;
    }
    [[nodiscard]] std::size_t count_empty_chunks() const noexcept {
        alloc::HeapCensus const counts = census();
        return counts.chunks().raw() - counts.chunks_with_taken_slots().raw();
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

    // Three bins of the smallest class, so a round of the slow paths refills and
    // flushes its bin.
    static constexpr std::size_t kSlowPathBlocks =
        3 * std::size_t{alloc::bin_capacity(alloc::SizeClass::constant<1>())};
    // A count that no round of the slow paths passes.
    static constexpr std::uint64_t kMostRoundPaths = 32;

    alloc::HeapState& heap_;
    core::FixedList<alloc::AddressWord, 2 * kSlowPathBlocks> kept_{};
};

// Runs body on a second thread, which has a heap of its own, with notes, and joins
// the thread.  The body holds the asserts.
template <class Body>
void run_with_notes(Body body, ::fixy::thread::ThreadOptions options = {}) {
    ::fixy::BgLoadCtx const bg{::foundation::effects::testing::bg()};
    auto const ended = ::fixy::thread::run_joined(bg, options, [body]() noexcept {
        core::Box<Notes> notes = core::mint_box<Notes>(::foundation::effects::testing::test().alloc);
        notes = core::with_mut(std::move(notes), [&body](Notes& held) noexcept {
            TestHeap heap{};
            body(heap, held);
        });
        return true;
    });
    CRUCIBLE_TEST_ASSERT(test_ctx(), ended.is_ok());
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

// No block stays live: the live step is more than the count, and the caller
// releases the block 0 with the others.
void take_write_and_release(TestHeap& heap, Notes& notes, alloc::SizeClass size_class, std::size_t count) noexcept {
    notes.uses.count = 0;
    for (std::size_t index = 0; index < count; ++index) {
        alloc::AddressWord const block = heap.take(size_class);
        heap.write(size_class, block, stamp_of(index));
        notes.blocks.set(block_at(index), block);
        notes.uses.mark(TestHeap::offset_of(block), alloc::slot_bytes(size_class).raw(), false);
    }
    for (std::size_t index = 0; index < count; ++index)
        heap.release(size_class, notes.blocks.at(block_at(index)));
    heap.flush();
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
    each_second_page,
    one_page_of_each_chunk
};

// Blocks of one page each, of which some went back and are free runs.  The stamp of a free block is zero.
class PageRuns final {
public:
    PageRuns(TestHeap& heap, Notes& notes, RunPlaces places) noexcept
        : heap_{heap},
          notes_{notes},
          count_{places == RunPlaces::each_second_page ? 6 * alloc::kPageSlice.runs : 5 * alloc::kPagesPerChunk} {
        notes.uses.count = 0;
        for (std::size_t index = 0; index < count_; ++index) {
            alloc::AddressWord const block = heap.take(page_class_of_test());
            std::uint64_t const offset = TestHeap::offset_of(block);
            std::size_t const chunks = notes.uses.count;
            static_cast<void>(notes.uses.ordinal_of(offset >> alloc::kChunkShift));
            bool const is_free = places == RunPlaces::each_second_page ? index % 2 != 0 : notes.uses.count != chunks;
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
// They ask for no page that went back, so a new frame of such a page stays.
void refused_run_of_a_list_goes_back_later(TestRunnerCtx const& test) {
    using Runs = RunsOfTwoSizes;
    core::Atomic<std::uint32_t> has_filter{0};
    run_two_owners(
        [&has_filter](TestHeap& heap, Notes& own) noexcept {
            alloc::SizeClass const page_class = page_class_of_test();
            heap.settle();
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
            heap.step();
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
        });
    if (has_filter.load_acquire() == 0) {
        core::report(core::Sink::Err, "[skipped] the host refuses a filter of the system calls of a thread\n");
        return;
    }
    pass(test, "  refused_run_of_a_list_goes_back_later: PASSED\n");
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
        if (turn % 10 == 0) TestHeap::end_task();
        if (turn % 64 == 0) static_cast<void>(heap.census());
    }
    for (; held != 0; --held)
        release_held(heap, notes, held - 1, held - 1);
    heap.flush();
    return hash.value;
}

// The classes of the blocks of the phase below, from the second one on, so the slow paths
// of the test use pages of their own.  The ticks between two flips empty each idle bin,
// which takes at most eight, and give the steps of the heap their slices.
constexpr std::uint32_t kPhaseClasses = 32;
constexpr std::uint64_t kPhaseTicks = 10;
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
            alloc::SizeClass const size_class = class_of(2 + draw_of(index) % kPhaseClasses);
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
    pass(test, "  steps_change_no_address: PASSED\n");
}

}  // namespace

int main() {
    TestRunnerCtx const test = test_ctx();
    // The first test wants the chunk 0, and it gives that one chunk back.  Then come
    // the addresses.  Each heap of that test takes its chunks in the order of their
    // addresses: from the fresh window, or from the one batch of the heap before it.
    // The chunks of a different test could break that order.
    rest_in_the_first_chunk_goes_on(test);
    steps_change_no_address(test);
    free_pages_of_each_class_go_back(test);
    live_page_between_free_ones_stays(test);
    used_page_waits_one_more_step(test);
    full_slab_forgets_its_pages(test);
    refused_page_goes_back_later(test);
    refused_list_in_a_chunk_waits_one_step_more(test);
    refused_run_of_a_list_goes_back_later(test);
    slices_of_a_step_give_one_run_each(test);
    step_walks_only_chunks_with_a_give(test);
    stop_in_a_chunk_keeps_a_fresh_page(test);
    flip_inside_a_step_starts_the_next_one(test);
    step_gives_whole_pages_of_the_host(test);
    use_of_a_part_counts_for_the_host_page(test);
    tick_steps_one_time_for_each_flip(test);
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
    slices_with_no_call_for_ranges_have_few_runs(test);
    pass(test, "test_alloc_page_return: PASSED\n");
    return 0;
}
