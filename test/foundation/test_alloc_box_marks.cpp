// The box marks of the slabs (foundation/alloc/Metadata.h) and the late answer of the purger
// (foundation/alloc/RunBox.h).  While an open box of a heap holds a page of a slab, the bit of the box is set
// in the record of the slab, so a take asks the boxes.  A page of an open box with no bit would go back while
// a block lives on it.  A box with an answer keeps its runs up to the next walk, and a take asks it nothing.
//
//   - A slab gets the bit when a slice fills the box, a take of one of its pages leaves the bit while the box
//     holds a different page of it, and the read of the answer clears it.  The same holds for a small slab,
//     for a medium one and for a chunk of large runs.
//   - A bit of a slab with no page in a box costs one look.  The take that looks clears it.
//   - A take between the call of the purger and the read of its answer uses the first pages of a run, some in
//     its middle or the last ones, and it ends before the read or after it.  The heap can turn busy before the
//     read, and the next walk makes its own calls then.  No page that the take used gets clean.
//   - The same for a take that fills its slab.  Then one block goes back first, or another thread gives each
//     block of the slab back in one envelope.
//   - A thread ends while an answer waits, and the next owner of its heap finds none.
//   - Units with no slab lie in the second box, and then slabs start in them, also after the heap returned the
//     first box alone.  Each new slab has the bit of the second box.
//   - Both boxes hold runs of one chunk of large blocks, and each take of such a block leaves the bits of both.
//   - A random program over all 64 classes with flips, ticks, calls of the purger and ends of tasks.  Each live
//     block keeps the words that the program wrote into each of its pages.
//
// After each call, each page of an open box has the bit of the box.  A second check reads no bit: it asks the
// bitmap for each slot that touches a page of an open box, and no such slot is taken.  After each read of an
// answer, no clean page of a slab with a free slot and of a unit with no slab has a frame of the kernel.  The
// test refuses huge pages, because one write would give each page of a chunk its frame.

#include <foundation/alloc/ChunkMap.h>
#include <foundation/alloc/HeapState.h>
#include <foundation/alloc/Layout.h>
#include <foundation/alloc/Metadata.h>
#include <foundation/alloc/Outbox.h>
#include <foundation/alloc/Root.h>
#include <foundation/alloc/RunBox.h>
#include <foundation/alloc/Window.h>
#include <foundation/heap/RawHeap.h>
#include <foundation/heap/RootTesting.h>

#include <fixy/Core.h>
#include <fixy/Ctx.h>
#include <fixy/check/Check.h>
#include <fixy/os/Pages.h>
#include <fixy/os/ThreadTasks.h>
#include <foundation/core/Compare.h>
#include <foundation/core/Philox.h>
#include <foundation/effects/Effect.h>

#include "../door_keys.h"
#include "chunk_frames.h"
#include "test_purger.h"
#include "this_cpu.h"

#include <cstddef>
#include <cstdint>

namespace {

namespace alloc = ::foundation::alloc;
namespace core = ::foundation::core;

using ::foundation::heap::RawHeap;
using ::foundation::heap::RootTesting;

constexpr ::foundation::effects::Test kEffect = ::foundation::effects::testing::test();
constexpr ::fixy::TestRunnerCtx kTest{kEffect};
constexpr std::uint64_t kPageBytes = std::uint64_t{1} << alloc::kPageShift;

[[nodiscard]] alloc::SizeClass class_of(std::uint32_t number) noexcept {
    return alloc::SizeClass::check(core::wrapping_narrow<std::uint8_t>(number)).expect("a class lies in 1 to 64");
}

// A live block of the test.
struct Block final {
    alloc::AddressWord address{0};
    std::uint32_t number = 1;
};

// The pages from first up to end of a slab or of a unit.
struct PagesOfSlab final {
    std::uint64_t first = 0;
    std::uint64_t end = 0;
};

// True when no taken slot of the slab touches one of the pages.  It reads the bitmap and no mark.
[[nodiscard]] bool are_pages_free(alloc::SlabMeta const& slab, alloc::SizeClass size_class,
                                  PagesOfSlab pages) noexcept {
    std::uint64_t const bytes = alloc::slot_bytes(size_class).raw();
    std::uint64_t const slots = alloc::slab_slots(size_class);
    std::uint64_t const end = core::min((pages.end * kPageBytes - 1) / bytes + 1, slots);
    for (std::uint64_t slot = pages.first * kPageBytes / bytes; slot < end;) {
        auto const free = static_cast<std::uint64_t>(slab.bitmap_word(alloc::BitmapWordIndex::mask(slot >> 6)));
        // A whole word of free slots counts at once.
        if (slot % 64 == 0 && slot + 64 <= end && free == ~std::uint64_t{0}) {
            slot += 64;
            continue;
        }
        if (((free >> (slot % 64)) & 1U) == 0) return false;
        ++slot;
    }
    return true;
}

// The place of the pages of a block in a run of a box.
enum class PlaceInRun : std::uint8_t {
    first,
    middle,
    last,
};

// The heap of the thread.  Few slow paths come between two flips, so the heap is slow and its purger makes
// the calls.
class SlowHeap final {
public:
    SlowHeap() noexcept : heap_{alloc::claim_thread_heap(kEffect.alloc)} {}

    [[nodiscard]] Block take(std::uint32_t number) noexcept {
        Block const block{.address = RawHeap::allocate(kEffect, heap_, class_of(number)), .number = number};
        end_chunk_ = core::max(end_chunk_, chunk_number_of(block) + 1);
        check_marks();
        return block;
    }
    void give(Block const& block) noexcept {
        RawHeap::release(kEffect, heap_, class_of(block.number), block.address);
        check_marks();
    }
    // The same for a block of the heap of another thread.
    void give_home(Block const& block) noexcept {
        RawHeap::release_any(kEffect, heap_, class_of(block.number), block.address);
    }
    void flush() noexcept {
        heap_.flush_bins();
        check_marks();
    }
    void end_task() noexcept {
        static_cast<void>(alloc::flush_thread_outbox(kEffect.alloc));
        check_marks();
    }
    // A take from an empty bin is one slow path.
    void run_slow_paths(std::uint64_t count) noexcept {
        for (std::uint64_t path = 0; path < count; ++path) {
            heap_.flush_bins();
            give(take(1));
        }
    }
    // Flips the epoch until a slice puts runs into a box.
    void fill_a_box() noexcept {
        for (int flip = 0; flip < 8 && !has_open_box(); ++flip) {
            TestPurger::flip();
            run_slow_paths(2 * alloc::kPageSliceGap);
        }
        CRUCIBLE_TEST_ASSERT(kTest, has_open_box());
    }
    // The same until both boxes have runs.  False when the free pages of the heap have too few runs.
    [[nodiscard]] bool can_fill_both_boxes() noexcept {
        for (int flip = 0; flip < 8 && !has_runs_in_both(); ++flip) {
            TestPurger::flip();
            run_slow_paths(2 * alloc::kPageSliceGap);
        }
        return has_runs_in_both();
    }
    // Lets the purger make each call, and the heap see each answer.  With no flip after the last step, no walk
    // reads an answer.
    void serve() noexcept {
        for (int turn = 0; turn < 8 && has_open_box(); ++turn) {
            TestPurger::serve_each_box();
            run_slow_paths(2 * alloc::kPageSliceGap);
        }
        CRUCIBLE_TEST_ASSERT(kTest, !has_open_box());
    }
    // Lets the walk of the next step read the answers that wait.
    void read_answers() noexcept {
        for (int flip = 0; flip < 8 && has_answer(); ++flip) {
            TestPurger::flip();
            run_slow_paths(2 * alloc::kPageSliceGap);
        }
        CRUCIBLE_TEST_ASSERT(kTest, !has_answer());
    }
    // Has so many slow paths before a flip that the heap is busy, and then walks each chunk of it with own calls.
    void walk_as_a_busy_heap() noexcept {
        run_slow_paths(alloc::kBusyHeapPaths);
        TestPurger::flip();
        run_slow_paths((end_chunk_ + 1) * alloc::kPageSliceGap);
    }
    // The same up to the step that finds no due page, so the free pages of the heap have no frame.
    void serve_and_read() noexcept {
        for (int turn = 0; turn < 4 || (turn < 16 && has_filled_box()); ++turn) {
            serve();
            TestPurger::flip();
            run_slow_paths(2 * alloc::kPageSliceGap);
        }
        CRUCIBLE_TEST_ASSERT(kTest, !has_filled_box());
    }

    // The number of the heap, which the next owner of the heap sees too.
    [[nodiscard]] std::uint32_t number() const noexcept {
        return std::uint32_t{static_cast<std::uint16_t>(heap_.self())};
    }
    [[nodiscard]] bool has_open_box() const noexcept { return RawHeap::has_open_box(kEffect, heap_); }
    [[nodiscard]] bool has_filled_box() const noexcept { return RawHeap::has_filled_box(kEffect, heap_); }
    [[nodiscard]] bool has_answer() const noexcept {
        return RawHeap::with_run_boxes(kEffect, heap_, [](alloc::HeapBoxes& boxes) noexcept {
            bool has_one = false;
            for (alloc::BoxPlace const place : core::IndexRange<alloc::kBoxesOfHeap>{})
                has_one = has_one || boxes.has_answer_at(place);
            return has_one;
        });
    }
    [[nodiscard]] bool has_runs_in_both() const noexcept {
        return RawHeap::with_run_boxes(kEffect, heap_, [](alloc::HeapBoxes& boxes) noexcept {
            return boxes.is_open_at(alloc::BoxPlace::mask(0)) && boxes.is_open_at(alloc::BoxPlace::mask(1));
        });
    }
    // The bits of the slab or of the chunk of large runs with the block.
    [[nodiscard]] alloc::BoxMarks marks_of(Block const& block) const noexcept {
        return RawHeap::box_marks_of(kEffect, heap_, class_of(block.number), block.address);
    }
    // True when the take of a block beside this one would ask the boxes.
    [[nodiscard]] bool has_mark(Block const& block) const noexcept { return marks_of(block) != alloc::BoxMarks{}; }

    // The pages of the block in a run with an answer: the first ones of the run, the last ones or others.
    // None when no such run holds the block.
    [[nodiscard]] core::Option<PlaceInRun> place_in_run(Block const& block) const noexcept {
        std::uint64_t const first = offset_of(block) >> alloc::kPageShift;
        std::uint64_t const last =
            (offset_of(block) + alloc::slot_bytes(class_of(block.number)).raw() - 1) >> alloc::kPageShift;
        return RawHeap::with_run_boxes(kEffect, heap_, [first, last](alloc::HeapBoxes& boxes) noexcept {
            core::Option<PlaceInRun> found{core::none};
            for (alloc::BoxPlace const place : core::IndexRange<alloc::kBoxesOfHeap>{}) {
                if (!boxes.has_answer_at(place)) continue;
                for (alloc::BoxedRun const& run : boxes.at(place).runs()) {
                    std::uint64_t const start =
                        std::uint64_t{run.chunk().raw()} * alloc::kPagesPerChunk + run.first().raw();
                    std::uint64_t const end = start + run.count();
                    if (first < start || last >= end) continue;
                    found = core::some(first == start    ? PlaceInRun::first
                                       : last == end - 1 ? PlaceInRun::last
                                                         : PlaceInRun::middle);
                }
            }
            return found;
        });
    }
    // True when a page of the block has a frame.
    [[nodiscard]] static bool has_frame(Block const& block) noexcept {
        ChunkFrames const frames{chunk_number_of(block)};
        std::uint64_t const first = offset_of(block) >> alloc::kPageShift;
        std::uint64_t const last =
            (offset_of(block) + alloc::slot_bytes(class_of(block.number)).raw() - 1) >> alloc::kPageShift;
        bool has_one = false;
        for (std::uint64_t page = first; page <= last; ++page)
            has_one = has_one || frames.has_frame(alloc::ChunkPageIndex::mask(page));
        return has_one;
    }
    // The reads of an answer that the check of the clean pages saw.
    [[nodiscard]] std::uint64_t count_checked_reads() const noexcept { return checked_reads_; }

    // Asks the kernel for each clean page of the chunks of the heap that hold a block of the test, or held one.
    void check_clean_pages() const noexcept {
        RootTesting::with_host_source(kEffect, [this](alloc::ChunkSource& source) noexcept {
            alloc::HeapId const self = alloc::heap_of(heap_.self()).expect("a claimed heap has the entry of a heap");
            alloc::AddressWord const base = alloc::alloc_root_.window(alloc::kHostWindow).base();
            for (std::uint64_t raw = 1; raw < end_chunk_; ++raw) {
                alloc::AddressWord const first_byte{static_cast<std::uint64_t>(base) + (raw << alloc::kChunkShift)};
                for (alloc::OwnedChunk const& chunk :
                     alloc::OwnedChunk::check(heap_.chunk_map(), first_byte, base, self)) {
                    core::Option<ChunkFrames> frames{core::none};
                    for (alloc::UnitIndex const unit : core::IndexRange<alloc::kUnitsPerChunk>{}) {
                        std::uint32_t const clean = clean_pages_of(source, alloc::ChunkVoucher::chunk_of(chunk), unit);
                        if (clean == 0) continue;
                        if (frames.is_none()) frames = core::some(ChunkFrames{raw});
                        for (ChunkFrames const& of_chunk : frames)
                            CRUCIBLE_TEST_ASSERT(kTest, !has_frame_in(of_chunk, unit, clean));
                    }
                }
            }
        });
    }

private:
    [[nodiscard]] static std::uint64_t offset_of(Block const& block) noexcept {
        return static_cast<std::uint64_t>(block.address)
             - static_cast<std::uint64_t>(alloc::alloc_root_.window(alloc::kHostWindow).base());
    }
    [[nodiscard]] static std::uint64_t chunk_number_of(Block const& block) noexcept {
        return offset_of(block) >> alloc::kChunkShift;
    }

    // The rule of the marks and the check that reads no mark, and the clean pages after each read of an answer.
    void check_marks() noexcept {
        bool const had_answer = had_answer_;
        had_answer_ = has_answer();
        if (had_answer && !had_answer_) {
            ++checked_reads_;
            check_clean_pages();
        }
        if (!has_open_box()) return;
        CRUCIBLE_TEST_ASSERT(kTest, RawHeap::count_boxed_units_with_no_mark(kEffect, heap_).raw() == 0);
        RootTesting::with_host_source(kEffect, [this](alloc::ChunkSource& source) noexcept {
            RawHeap::with_run_boxes(kEffect, heap_, [this, &source](alloc::HeapBoxes& boxes) noexcept {
                for (alloc::BoxPlace const place : core::IndexRange<alloc::kBoxesOfHeap>{}) {
                    if (!boxes.is_open_at(place)) continue;
                    for (alloc::BoxedRun const& run : boxes.at(place).runs())
                        CRUCIBLE_TEST_ASSERT(kTest, is_run_free(source, run));
                }
            });
        });
    }

    [[nodiscard]] static bool has_frame_in(ChunkFrames const& frames, alloc::UnitIndex unit,
                                           std::uint32_t pages) noexcept {
        bool has_one = false;
        for (std::uint64_t page = 0; page < alloc::kPagesPerUnit; ++page) {
            bool const is_asked = ((pages >> page) & 1U) != 0;
            alloc::ChunkPageIndex const of_chunk =
                alloc::ChunkPageIndex::mask(unit.raw() * alloc::kPagesPerUnit + page);
            has_one = has_one || (is_asked && frames.has_frame(of_chunk));
        }
        return has_one;
    }
    // The clean pages of a unit, one bit for each page.  The sets of a full slab have no meaning, and a live
    // large block leaves its units out of the sets.
    [[nodiscard]] static std::uint32_t clean_pages_of(alloc::ChunkSource& source, alloc::ChunkBuilt built,
                                                      alloc::UnitIndex unit) noexcept {
        auto const record = source.chunk_view().at(built);
        auto const clean_units = static_cast<std::uint32_t>(record->unit_set(alloc::PageSet::clean));
        constexpr std::uint32_t kEachPage = (std::uint32_t{1} << alloc::kPagesPerUnit) - 1;
        std::uint32_t const of_unit = ((clean_units >> unit.raw()) & 1U) != 0 ? kEachPage : 0;
        if (record->role() == alloc::ChunkRole::large_runs) return of_unit;
        // A medium slab has the record of the first unit.
        core::FixedArray<alloc::UnitIndex, 2> const holders{alloc::UnitIndex::mask(0), unit};
        for (alloc::UnitIndex const first : holders) {
            for (alloc::SlabBuilt const slab : alloc::ChunkVoucher::slab_of(source.chunk_view(), built, first)) {
                auto const meta = source.slab_view().at(slab);
                for (alloc::SizeClass const size_class : meta->size_class()) {
                    bool const is_medium = alloc::slab_kind_of(size_class) == alloc::SlabKind::medium;
                    if (!is_medium && first != unit) continue;
                    if (meta->free_count().raw() == 0) return 0;
                    if (is_medium) return meta->medium_pages(alloc::PageSet::clean).of_unit(unit);
                    return core::wrapping_narrow<std::uint32_t>(static_cast<std::uint64_t>(
                        meta->page_word(alloc::PageSet::clean, alloc::SlabKind::small, alloc::PageWordIndex::mask(0))));
                }
            }
        }
        return of_unit;
    }

    // True when no live or binned block touches a page of the run.  A unit with no slab has no block.
    [[nodiscard]] bool is_run_free(alloc::ChunkSource& source, alloc::BoxedRun const& run) const noexcept {
        alloc::HeapId const self = alloc::heap_of(heap_.self()).expect("a claimed heap has the entry of a heap");
        alloc::AddressWord const base = alloc::alloc_root_.window(alloc::kHostWindow).base();
        alloc::AddressWord const first_byte{static_cast<std::uint64_t>(base)
                                            + (std::uint64_t{run.chunk().raw()} << alloc::kChunkShift)};
        alloc::OwnedChunk const chunk = alloc::OwnedChunk::check(heap_.chunk_map(), first_byte, base, self)
                                            .expect("the heap owns each chunk of its boxes");
        alloc::ChunkBuilt const built = alloc::ChunkVoucher::chunk_of(chunk);
        auto const record = source.chunk_view().at(built);
        PagesOfSlab const pages{.first = run.first().raw(), .end = run.first().raw() + run.count()};
        std::uint64_t const last_unit = (pages.end - 1) / alloc::kPagesPerUnit;
        // True when the slab of the unit has the kind and a taken slot on one of the pages.
        auto const has_taken_slot = [&source, built](std::uint64_t unit, alloc::SlabKind kind,
                                                     PagesOfSlab of_slab) noexcept {
            alloc::UnitIndex const index = alloc::UnitIndex::mask(unit);
            for (alloc::SlabBuilt const slab : alloc::ChunkVoucher::slab_of(source.chunk_view(), built, index)) {
                auto const meta = source.slab_view().at(slab);
                for (alloc::SizeClass const size_class : meta->size_class())
                    if (alloc::slab_kind_of(size_class) == kind) return !are_pages_free(*meta, size_class, of_slab);
            }
            return false;
        };
        for (std::uint64_t unit = pages.first / alloc::kPagesPerUnit; unit <= last_unit; ++unit) {
            if (record->role() == alloc::ChunkRole::large_runs) {
                if (((static_cast<std::uint32_t>(record->free_units()) >> unit) & 1U) == 0) return false;
                continue;
            }
            std::uint64_t const first_page = unit * alloc::kPagesPerUnit;
            PagesOfSlab const of_unit{.first = core::max(pages.first, first_page) - first_page,
                                      .end = core::min(pages.end, first_page + alloc::kPagesPerUnit) - first_page};
            if (has_taken_slot(unit, alloc::SlabKind::small, of_unit)) return false;
        }
        // A medium slab has the record of the first unit, and it holds each page of the chunk.
        return record->role() == alloc::ChunkRole::large_runs || !has_taken_slot(0, alloc::SlabKind::medium, pages);
    }

    alloc::HeapState& heap_;
    // The number behind the last chunk with a block of the test.
    std::uint64_t end_chunk_ = 1;
    std::uint64_t checked_reads_ = 0;
    bool had_answer_ = false;
};

// The word of a page of a block, which no other block has.
[[nodiscard]] std::uint64_t word_of(std::uint64_t place) noexcept { return place * 0x9E3779B97F4A7C15ULL | 1U; }

// Calls visit with the place of the first whole word of the block in each page of it.
template <class Visit>
void visit_pages(Block const& block, Visit const& visit) noexcept {
    std::uint64_t const first = static_cast<std::uint64_t>(block.address);
    std::uint64_t const end = first + alloc::slot_bytes(class_of(block.number)).raw();
    for (std::uint64_t place = first; place < end; place = (place | (kPageBytes - 1)) + 1)
        visit(alloc::AddressWord{place});
}
void write_words(Block const& block) noexcept {
    visit_pages(block, [](alloc::AddressWord place) noexcept {
        RawHeap::write_first_word(kEffect, place, word_of(static_cast<std::uint64_t>(place)));
    });
}
void check_words(Block const& block) noexcept {
    visit_pages(block, [](alloc::AddressWord place) noexcept {
        std::uint64_t const word = word_of(static_cast<std::uint64_t>(place));
        CRUCIBLE_TEST_ASSERT(kTest, RawHeap::read_first_word(kEffect, place) == word);
    });
}

// The most blocks of a case, and the most live blocks of the random program.
constexpr std::size_t kMostBlocks = 600;
using Blocks = core::FixedList<Block, kMostBlocks>;

[[nodiscard]] Block block_at(Blocks const& blocks, std::size_t place) noexcept {
    return *blocks.view().get(place).expect("a block of the list");
}

// The blocks of a class that fill two chunks.  The first one and the last one stay live, and the ones between
// them go back.  So the box gets runs in the slab or in the chunk of the first one.
void test_marks_of_one_class(std::uint32_t number) {
    SlowHeap heap{};
    heap.serve_and_read();
    Blocks blocks{};
    std::uint64_t const bytes = alloc::slot_bytes(class_of(number)).raw();
    std::uint64_t const count = core::min(2 * std::uint64_t{alloc::kChunkBytes} / bytes, std::uint64_t{kMostBlocks});
    for (std::uint64_t index = 0; index < count; ++index) {
        Block const block = heap.take(number);
        write_words(block);
        static_cast<void>(blocks.append(block).expect("the list has room for the blocks of a case"));
    }
    Block const kept = block_at(blocks, 0);
    CRUCIBLE_TEST_ASSERT(kTest, !heap.has_mark(kept));
    for (std::size_t place = 1; place + 1 < blocks.size(); ++place)
        heap.give(block_at(blocks, place));
    heap.flush();
    heap.fill_a_box();
    CRUCIBLE_TEST_ASSERT(kTest, heap.has_mark(kept));
    // The lowest free block comes first, so this one lies beside the first one.  The box keeps the pages of
    // the blocks behind it.
    Block const taken = heap.take(number);
    write_words(taken);
    CRUCIBLE_TEST_ASSERT(kTest, heap.has_mark(kept));
    heap.serve_and_read();
    CRUCIBLE_TEST_ASSERT(kTest, !heap.has_mark(kept));
    check_words(kept);
    check_words(taken);
    check_words(block_at(blocks, blocks.size() - 1));
    heap.give(taken);
    heap.give(kept);
    heap.give(block_at(blocks, blocks.size() - 1));
    heap.flush();
}

void test_marks_of_each_kind() {
    // Classes of 4 KiB, 64 KiB, 256 KiB and 320 KiB.
    core::FixedArray<std::uint32_t, 4> const numbers{28U, 44U, 52U, 53U};
    for (std::uint32_t const number : numbers)
        test_marks_of_one_class(number);
    ::fixy::check::pass(kTest, "  a slab has the bit while a box holds a page of it: PASSED\n");
}

// Each block between the first one and the last one goes out again before the purger looks.  Then no box holds
// a page of the slab, and the last take cleared its bit.
void test_last_take_clears_the_bit() {
    constexpr std::uint32_t kNumber = 52;
    SlowHeap heap{};
    heap.serve_and_read();
    Blocks blocks{};
    for (std::uint32_t index = 0; index < alloc::slab_slots(class_of(kNumber)); ++index)
        static_cast<void>(blocks.append(heap.take(kNumber)).expect("the list has room for one slab"));
    heap.flush();
    Block const kept = block_at(blocks, 0);
    for (std::size_t place = 1; place < blocks.size(); ++place)
        heap.give(block_at(blocks, place));
    heap.flush();
    heap.fill_a_box();
    CRUCIBLE_TEST_ASSERT(kTest, heap.has_mark(kept));
    for (std::size_t place = 1; place < blocks.size(); ++place)
        write_words(heap.take(kNumber));
    CRUCIBLE_TEST_ASSERT(kTest, !heap.has_mark(kept));
    heap.serve_and_read();
    for (std::size_t place = 1; place < blocks.size(); ++place)
        check_words(block_at(blocks, place));
    for (Block const& block : blocks.view())
        heap.give(block);
    heap.flush();
    ::fixy::check::pass(kTest, "  the last take of a page of a box clears the bit: PASSED\n");
}

// The options of each thread of the test: the CPU on which the first call ran.  A thread adopts a heap of its
// own node, and it takes the dirty chunks of that node first.
[[nodiscard]] ::fixy::thread::ThreadOptions const& options_of_test() noexcept {
    static ::fixy::thread::ThreadOptions const one_cpu = options_on_this_cpu();
    return one_cpu;
}

// Runs body on a thread of its own, which ends before the next one starts.  So the heap of an ended thread and
// its chunks wait for the next thread.
template <class Body>
void run_on_a_thread(Body body) {
    ::fixy::BgLoadCtx const bg{::foundation::effects::testing::bg()};
    auto const ended = ::fixy::thread::run_joined(bg, options_of_test(), [body]() noexcept {
        SlowHeap heap{};
        return body(heap);
    });
    CRUCIBLE_TEST_ASSERT(kTest, ended.is_ok());
}

// The class of one page, and a class of small slots whose first refill leaves free slots in a new slab.
constexpr std::uint32_t kPageClass = 28;
constexpr std::uint32_t kSmallClass = 12;

// Takes count blocks of the class and appends them.
void take_blocks(SlowHeap& heap, Blocks& blocks, std::uint32_t number, std::size_t count) noexcept {
    for (std::size_t index = 0; index < count; ++index) {
        Block const block = heap.take(number);
        write_words(block);
        static_cast<void>(blocks.append(block).expect("the list has room for the blocks of a case"));
    }
}
// Gives each second block from first on up to end back, and leaves the others in the list.
void give_each_second(SlowHeap& heap, Blocks& blocks, std::size_t first) noexcept {
    Blocks live{};
    for (std::size_t place = 0; place < blocks.size(); ++place) {
        Block const block = block_at(blocks, place);
        if (place >= first && (place - first) % 2 == 1) {
            heap.give(block);
        } else {
            static_cast<void>(live.append(block).expect("no more blocks than before"));
        }
    }
    blocks = live;
    heap.flush();
}
void give_all(SlowHeap& heap, Blocks const& blocks) noexcept {
    for (Block const& block : blocks.view()) {
        check_words(block);
        heap.give(block);
    }
    heap.flush();
}

constexpr alloc::BoxMarks kSecondBox = alloc::mark_of(alloc::BoxPlace::mask(1));
constexpr alloc::BoxMarks kBothBoxes = alloc::with_marks(alloc::mark_of(alloc::BoxPlace::mask(0)), kSecondBox);

// Who makes the calls while the slabs start.
enum class Service : std::uint8_t {
    // The boxes wait for a purger.
    waits,
    // The service ended, and the heap made the call for the first box itself.
    first_box_returned,
};

// The heap starts its slabs in a dirty chunk, so its units with no slab have frames.  With count blocks of one
// page and each second one free, the single runs fill the first box, and the second one holds the rest and the
// units behind them.  True when a slab started in such a unit with the bit of the second box alone.
[[nodiscard]] bool can_start_slabs_in_the_second_box(SlowHeap& heap, std::size_t count, Service service) noexcept {
    Blocks blocks{};
    take_blocks(heap, blocks, kPageClass, count);
    give_each_second(heap, blocks, 0);
    bool has_started = false;
    if (heap.can_fill_both_boxes()) {
        if (service == Service::first_box_returned) {
            TestPurger::close_boxes();
            // One slice makes the call for one box.
            heap.run_slow_paths(alloc::kPageSliceGap);
        }
        // A take from a slab of the first box writes the exact bits of that slab.
        take_blocks(heap, blocks, kPageClass, 1);
        // The slabs of the small class start in the units behind the ones of the pages.  Some slow paths later,
        // the heap returns the second box too, so the look comes behind each take.
        for (int take = 0; take < 300; ++take) {
            take_blocks(heap, blocks, kSmallClass, 1);
            has_started = has_started || heap.marks_of(block_at(blocks, blocks.size() - 1)) == kSecondBox;
        }
        if (service == Service::first_box_returned) TestPurger::serve_boxes();
    }
    // The purger makes the calls that wait, and no word of a live block is lost.
    heap.serve_and_read();
    give_all(heap, blocks);
    return has_started;
}

void test_slabs_start_in_the_second_box() {
    core::FixedArray<Service, 2> const services{Service::waits, Service::first_box_returned};
    for (Service const service : services) {
        core::Atomic<std::uint32_t> started{0};
        for (std::size_t count = 100; count <= 190; count += 15) {
            // This thread leaves dirty chunks, because each of its blocks went back.
            run_on_a_thread([](SlowHeap& heap) noexcept {
                Blocks blocks{};
                take_blocks(heap, blocks, kPageClass, kMostBlocks);
                give_all(heap, blocks);
                return true;
            });
            run_on_a_thread([&started, count, service](SlowHeap& heap) noexcept {
                bool const has_started = can_start_slabs_in_the_second_box(heap, count, service);
                static_cast<void>(started.fetch_add_acq_rel(has_started ? 1 : 0));
                return true;
            });
        }
        CRUCIBLE_TEST_ASSERT(kTest, started.load_acquire() != 0);
    }
    ::fixy::check::pass(kTest, "  a slab that starts in a unit of the second box has its bit: PASSED\n");
}

// The first box ends in the middle of a chunk of large blocks, and the second one holds the other runs of that
// chunk.  The count of the single runs before the chunk decides where the first box ends, so the case tries
// some counts.
void test_large_takes_beside_two_boxes() {
    constexpr std::uint32_t kLargeClass = 53;
    core::Atomic<std::uint32_t> met{0};
    for (std::size_t count = 80; count <= 104; count += 2) {
        run_on_a_thread([&met, count](SlowHeap& heap) noexcept {
            Blocks blocks{};
            take_blocks(heap, blocks, kPageClass, count);
            give_each_second(heap, blocks, 0);
            std::size_t const first = blocks.size();
            // Two chunks of six blocks.
            take_blocks(heap, blocks, kLargeClass, 12);
            give_each_second(heap, blocks, first);
            if (heap.can_fill_both_boxes()) {
                // Each take gets the lowest free run, so it meets the first box and then the second one.
                for (int take = 0; take < 6; ++take) {
                    for (Block const& block : blocks.view())
                        if (block.number == kLargeClass && heap.marks_of(block) == kBothBoxes)
                            static_cast<void>(met.fetch_add_acq_rel(1));
                    take_blocks(heap, blocks, kLargeClass, 1);
                }
            }
            heap.serve_and_read();
            give_all(heap, blocks);
            return true;
        });
    }
    CRUCIBLE_TEST_ASSERT(kTest, met.load_acquire() != 0);
    ::fixy::check::pass(kTest, "  large takes leave the bits of both boxes: PASSED\n");
}

// Two pages in one block, whose small slab has 8 slots.
constexpr std::uint32_t kTwoPageClass = 32;
constexpr std::size_t kSlotsOfTwoPages = alloc::slab_slots(alloc::SizeClass::constant<kTwoPageClass>());

// Gives the blocks from first up to end back, and leaves the others in the list.
void give_range(SlowHeap& heap, Blocks& blocks, std::size_t first, std::size_t end) noexcept {
    Blocks live{};
    for (std::size_t place = 0; place < blocks.size(); ++place) {
        Block const block = block_at(blocks, place);
        if (place >= first && place < end) {
            heap.give(block);
        } else {
            static_cast<void>(live.append(block).expect("no more blocks than before"));
        }
    }
    blocks = live;
    heap.flush();
}

// The end of the block that takes pages of a run with an answer.
enum class EndOfTake : std::uint8_t {
    before_the_read,
    // The heap turns busy after the take, so the walk behind the read makes its own calls.
    before_the_read_of_a_busy_heap,
    after_the_read,
};

// A run of free pages lies behind the first block and before the last one.  The purger gives it back, and then
// a take uses pages at the place in the run before the heap reads the answer.  number is the class of the take.
void take_behind_an_answer(SlowHeap& heap, Blocks& blocks, std::uint32_t number, PlaceInRun place,
                           EndOfTake end) noexcept {
    heap.fill_a_box();
    heap.serve();
    CRUCIBLE_TEST_ASSERT(kTest, heap.has_answer());
    Block const taken = heap.take(number);
    core::Option<PlaceInRun> const found = heap.place_in_run(taken);
    CRUCIBLE_TEST_ASSERT(kTest, found == core::some(place));
    CRUCIBLE_TEST_ASSERT(kTest, !SlowHeap::has_frame(taken));
    write_words(taken);
    CRUCIBLE_TEST_ASSERT(kTest, heap.has_answer() && SlowHeap::has_frame(taken));
    if (end != EndOfTake::after_the_read) {
        heap.give(taken);
        heap.flush();
    }
    std::uint64_t const reads = heap.count_checked_reads();
    if (end == EndOfTake::before_the_read_of_a_busy_heap) heap.walk_as_a_busy_heap();
    heap.read_answers();
    CRUCIBLE_TEST_ASSERT(kTest, heap.count_checked_reads() > reads);
    if (end == EndOfTake::after_the_read) {
        check_words(taken);
        heap.give(taken);
        heap.flush();
    }
    // The page is free, so it goes back like each other one.
    heap.serve_and_read();
    CRUCIBLE_TEST_ASSERT(kTest, !SlowHeap::has_frame(taken));
    give_all(heap, blocks);
}

void test_take_behind_an_answer() {
    core::FixedArray<EndOfTake, 3> const ends{EndOfTake::before_the_read, EndOfTake::before_the_read_of_a_busy_heap,
                                              EndOfTake::after_the_read};
    for (EndOfTake const end : ends) {
        // The lowest free block comes first, so it lies on the first pages of the run.
        core::FixedArray<std::uint32_t, 3> const numbers{kPageClass, 44U, 53U};
        for (std::uint32_t const number : numbers) {
            run_on_a_thread([number, end](SlowHeap& heap) noexcept {
                heap.serve_and_read();
                Blocks blocks{};
                take_blocks(heap, blocks, number, 6);
                give_range(heap, blocks, 1, 5);
                take_behind_an_answer(heap, blocks, number, PlaceInRun::first, end);
                return true;
            });
        }
        // Two slabs of one page a block lie around a slab of two pages a block.  The run ends with the first
        // block of the slab between them, or it goes on over that whole slab.
        core::FixedArray<PlaceInRun, 2> const places{PlaceInRun::last, PlaceInRun::middle};
        for (PlaceInRun const place : places) {
            run_on_a_thread([place, end](SlowHeap& heap) noexcept {
                heap.serve_and_read();
                Blocks blocks{};
                take_blocks(heap, blocks, kPageClass, alloc::kPagesPerUnit);
                take_blocks(heap, blocks, kTwoPageClass, kSlotsOfTwoPages);
                take_blocks(heap, blocks, kPageClass, alloc::kPagesPerUnit);
                std::size_t const between = place == PlaceInRun::last ? 1 : kSlotsOfTwoPages + 4;
                give_range(heap, blocks, 1, alloc::kPagesPerUnit + between);
                take_behind_an_answer(heap, blocks, kTwoPageClass, place, end);
                return true;
            });
        }
    }
    ::fixy::check::pass(kTest, "  no page that a take used behind an answer gets clean: PASSED\n");
}

// A thread ends while an answer waits, and a live block keeps its heap.  The next owner of the heap finds no
// box with runs.
void test_end_of_a_thread_reads_the_answers() {
    core::Atomic<std::uint64_t> kept{0};
    core::Atomic<std::uint32_t> number{0};
    run_on_a_thread([&kept, &number](SlowHeap& heap) noexcept {
        heap.serve_and_read();
        Blocks blocks{};
        take_blocks(heap, blocks, kPageClass, 6);
        give_range(heap, blocks, 1, blocks.size());
        heap.fill_a_box();
        heap.serve();
        CRUCIBLE_TEST_ASSERT(kTest, heap.has_answer());
        kept.store_release(static_cast<std::uint64_t>(block_at(blocks, 0).address));
        number.store_release(heap.number());
        return true;
    });
    run_on_a_thread([&kept, &number](SlowHeap& heap) noexcept {
        CRUCIBLE_TEST_ASSERT(kTest, heap.number() == number.load_acquire() && !heap.has_filled_box());
        Block const block{.address = alloc::AddressWord{kept.load_acquire()}, .number = kPageClass};
        check_words(block);
        heap.give(block);
        heap.flush();
        return true;
    });
    ::fixy::check::pass(kTest, "  the end of a thread leaves no answer in a box: PASSED\n");
}

// Who gives the blocks of the full slab back.
enum class Giver : std::uint8_t {
    // The heap gives one block back that no run held.
    own_heap,
    // Another thread gives each block back, so one envelope frees the whole slab.
    other_thread,
};

// The take that uses the one free block of a slab leaves the aged bits of its pages.  So the read of the answer
// makes these pages clean while the block lives.  The first free slot of the slab ends both page sets.
void fill_a_slab_behind_an_answer(std::uint32_t number, Giver giver) {
    core::Atomic<std::uint32_t> looks{0};
    run_on_a_thread([number, giver, &looks](SlowHeap& heap) noexcept {
        heap.serve_and_read();
        Blocks blocks{};
        std::size_t const slots = alloc::slab_slots(class_of(number));
        take_blocks(heap, blocks, number, slots);
        give_range(heap, blocks, 2, 3);
        heap.fill_a_box();
        heap.serve();
        take_blocks(heap, blocks, number, 1);
        Block const taken = block_at(blocks, blocks.size() - 1);
        CRUCIBLE_TEST_ASSERT(kTest, heap.place_in_run(taken).is_some());
        heap.read_answers();
        if (giver == Giver::own_heap) {
            give_range(heap, blocks, 0, 1);
        } else {
            run_on_a_thread([blocks](SlowHeap& other) noexcept {
                for (Block const& block : blocks.view()) {
                    check_words(block);
                    other.give_home(block);
                }
                other.end_task();
                return true;
            });
            blocks = Blocks{};
            heap.run_slow_paths(2 * alloc::kHeapTickPeriod);
        }
        heap.check_clean_pages();
        static_cast<void>(looks.fetch_add_acq_rel(1));
        give_all(heap, blocks);
        heap.serve_and_read();
        CRUCIBLE_TEST_ASSERT(kTest, !SlowHeap::has_frame(taken));
        return true;
    });
    CRUCIBLE_TEST_ASSERT(kTest, looks.load_acquire() == 1);
}

void test_full_slab_behind_an_answer() {
    core::FixedArray<std::uint32_t, 3> const numbers{kPageClass, kTwoPageClass, 52U};
    core::FixedArray<Giver, 2> const givers{Giver::own_heap, Giver::other_thread};
    for (std::uint32_t const number : numbers)
        for (Giver const giver : givers)
            fill_a_slab_behind_an_answer(number, giver);
    ::fixy::check::pass(kTest, "  the first free slot of a full slab ends its page sets: PASSED\n");
}

// The turns of the random program, its key, and the most bytes that it holds.
constexpr std::uint64_t kTurns = 24000;
constexpr std::uint64_t kProgramKey = 0x424F584DULL;
constexpr std::uint64_t kMostBytes = std::uint64_t{96} << 20;

// The live blocks grow and shrink in waves, so many slabs and many chunks go empty, and a slab starts again
// with a different class.  A wave uses few classes.
void test_random_program() {
    SlowHeap heap{};
    heap.serve_and_read();
    Blocks live{};
    std::uint64_t bytes = 0;
    std::uint64_t turns_beside_a_box = 0;
    std::uint64_t draws = 0;
    auto const draw = [&draws](std::uint32_t bound) noexcept {
        core::Philox4x32::Counter const words = core::Philox4x32::generate(draws++, kProgramKey);
        return words.at(core::Index<4>::mask(0)) % bound;
    };
    std::uint32_t first_class = 1;
    for (std::uint64_t turn = 0; turn < kTurns; ++turn) {
        bool const is_growing = turn / 400 % 2 == 0;
        if (turn % 800 == 0) first_class = 1 + draw(alloc::kSizeClassCount - 7);
        std::uint32_t const number = draw(4) == 0 ? 1 + draw(alloc::kSizeClassCount) : first_class + draw(8);
        std::uint64_t const slot = alloc::slot_bytes(class_of(number)).raw();
        bool const has_room = live.size() < kMostBlocks && bytes + slot <= kMostBytes;
        if (has_room && draw(10) < (is_growing ? 8U : 2U)) {
            Block const block = heap.take(number);
            write_words(block);
            static_cast<void>(live.append(block).expect("the test above found room"));
            bytes += slot;
        } else if (live.size() != 0) {
            std::uint32_t const drawn = draw(core::wrapping_narrow<std::uint32_t>(live.size()));
            Block const last = live.take_last().expect("the list holds a block");
            Block freed = last;
            if (drawn < live.size()) {
                freed = block_at(live, drawn);
                live.set(core::Index<kMostBlocks>::check(drawn).expect("the test above found the place"), last);
            }
            check_words(freed);
            heap.give(freed);
            bytes -= alloc::slot_bytes(class_of(freed.number)).raw();
        }
        if (draw(8) == 0) heap.flush();
        if (draw(60) == 0) TestPurger::flip();
        if (draw(12) == 0) heap.run_slow_paths(4);
        if (draw(400) == 0) heap.run_slow_paths(alloc::kHeapTickPeriod);
        if (draw(16) == 0) heap.end_task();
        // The purger is late sometimes, so the takes meet boxes that wait, boxes with an answer and none.
        if (draw(turn / 2000 % 3 == 0 ? 200 : 6) == 0) TestPurger::serve_boxes();
        if (heap.has_open_box()) ++turns_beside_a_box;
    }
    for (Block const& block : live.view()) {
        check_words(block);
        heap.give(block);
    }
    heap.flush();
    // A program with few boxes would show nothing.
    CRUCIBLE_TEST_ASSERT(kTest, turns_beside_a_box > kTurns / 10);
    ::fixy::check::pass(kTest, "  random program beside a purger: PASSED\n");
}

}  // namespace

int main() {
    constexpr ::fixy::InitLoadCtx kStartup{::foundation::effects::testing::init()};
    static_cast<void>(
        ::fixy::pages::exchange_thp_setting(kStartup, ::crucible::test::door_key_v<::crucible::test::DoorCall::prctl>,
                                            ::fixy::pages::ThpSetting::refused)
            .expect("the kernel refuses huge pages to this process"));
    // The claim makes the root ready, and the first look opens the chain of the boxes.
    static_cast<void>(alloc::claim_thread_heap(kEffect.alloc));
    TestPurger::serve_boxes();
    test_marks_of_each_kind();
    test_last_take_clears_the_bit();
    test_slabs_start_in_the_second_box();
    test_large_takes_beside_two_boxes();
    test_take_behind_an_answer();
    test_end_of_a_thread_reads_the_answers();
    test_full_slab_behind_an_answer();
    test_random_program();
    TestPurger::close_boxes();
    ::fixy::check::pass(kTest, "test_alloc_box_marks: all tests passed\n");
    return 0;
}
