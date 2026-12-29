// The census of a slab (foundation/alloc/FreePages.h) against its definition: a page is free when
// each slot that touches it is free.  The test asks each page of the slab for its first slot and
// for its last one, and it reads each slot between them.  Its bitmaps are:
//   - No free slot, and each slot free.
//   - Each single slot and each pair of neighbors, as the only free slots and as the only taken ones.
//   - Each second slot, which gives the most runs.
//   - Random bitmaps of a fixed key, with few, with half and with most of the slots free.
// The census of a medium slab starts at a unit and goes on by one unit at a time.
//
// The slices of a page step over one medium chunk against a step that goes from page to page.  After
// each slice, the cursor, both page sets and the mark of the slab are the same.  The slices have one
// run, three runs and no bound.  The pages of the host have 4 KiB and 64 KiB, and the kernel takes
// each run or refuses each one.

#include <foundation/alloc/FreePages.h>

#include <foundation/alloc/ChunkMap.h>
#include <foundation/alloc/HeapState.h>
#include <foundation/alloc/Layout.h>
#include <foundation/alloc/Metadata.h>
#include <foundation/alloc/Root.h>
#include <foundation/alloc/Window.h>
#include <foundation/heap/RawHeap.h>
#include <foundation/heap/RootTesting.h>

#include <fixy/Core.h>
#include <fixy/Ctx.h>
#include <fixy/check/Check.h>
#include <fixy/os/ChunkSourceTesting.h>
#include <foundation/core/Compare.h>
#include <foundation/core/Philox.h>
#include <foundation/effects/Effect.h>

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

// The free slots of a slab of the test, one bit for each slot.
using FreeSlots = core::FixedArray<std::uint64_t, alloc::kSlabBitmapWords>;
using SlotWord = core::Index<alloc::kSlabBitmapWords>;

[[nodiscard]] bool is_free(FreeSlots const& free, std::uint64_t slot) noexcept {
    return ((free.at(SlotWord::mask(slot >> 6)) >> (slot & 63U)) & 1U) != 0;
}

[[nodiscard]] FreeSlots with_slot(FreeSlots free, std::uint64_t slot, bool becomes_free) noexcept {
    SlotWord const word = SlotWord::mask(slot >> 6);
    std::uint64_t const bit = std::uint64_t{1} << (slot & 63U);
    free.set(word, becomes_free ? free.at(word) | bit : free.at(word) & ~bit);
    return free;
}

// One class with the count of its slots and with their bytes.
struct SlabShape final {
    alloc::SizeClass size_class;
    std::uint64_t slots = 0;
    std::uint64_t bytes = 0;

    explicit SlabShape(std::uint32_t number) noexcept
        : size_class{alloc::SizeClass::check(core::wrapping_narrow<std::uint8_t>(number))
                         .expect("a class of the test lies in 1 to 64")},
          slots{alloc::slab_slots(size_class)},
          bytes{alloc::slot_bytes(size_class).raw()} {}

    // The definition, for one page of the slab.
    [[nodiscard]] bool is_page_free(FreeSlots const& free, std::uint64_t page) const noexcept {
        std::uint64_t const last = (page * kPageBytes + kPageBytes - 1) / bytes;
        for (std::uint64_t slot = page * kPageBytes / bytes; slot <= last && slot < slots; ++slot)
            if (!is_free(free, slot)) return false;
        return true;
    }

    [[nodiscard]] FreeSlots filled_with(bool are_free) const noexcept {
        FreeSlots free{};
        for (std::uint64_t slot = 0; slot < slots; ++slot)
            free = with_slot(free, slot, are_free);
        return free;
    }
};

// Compares a census from the first page of a unit on, which goes on by one unit at a time as a step does.
void compare_medium_census(SlabShape const& shape, FreeSlots const& free, alloc::SlabMeta const& slab,
                           alloc::UnitIndex first_unit) noexcept {
    alloc::MediumCensus census{shape.size_class, alloc::ChunkPageIndex::mask(first_unit.raw() * alloc::kPagesPerUnit)};
    for (std::uint64_t unit = first_unit.raw(); unit < alloc::kUnitsPerChunk; ++unit) {
        std::uint64_t const first_page = unit * alloc::kPagesPerUnit;
        census.extend_to(first_page + alloc::kPagesPerUnit, slab);
        CRUCIBLE_TEST_ASSERT(kTest, census.has_pages_up_to(first_page + alloc::kPagesPerUnit));
        std::uint32_t const of_unit = census.of_unit(alloc::UnitIndex::mask(unit));
        for (std::uint32_t page = 0; page < alloc::kPagesPerUnit; ++page)
            CRUCIBLE_TEST_ASSERT(kTest, (((of_unit >> page) & 1U) != 0) == shape.is_page_free(free, first_page + page));
    }
}

// Compares the census of one slab with the definition, page after page.  The census of a medium slab
// starts at the first page of the chunk, and again at the unit first_unit.
void compare_census(SlabShape const& shape, FreeSlots const& free, alloc::UnitIndex first_unit) noexcept {
    alloc::SlabMeta slab{};
    for (SlotWord const word : core::IndexRange<alloc::kSlabBitmapWords>{})
        slab.set_bitmap_word(word, alloc::SlotBits{free.at(word)});
    if (alloc::slab_kind_of(shape.size_class) == alloc::SlabKind::small) {
        std::uint32_t const pages = alloc::free_pages_of_small(slab, shape.size_class);
        for (std::uint32_t page = 0; page < alloc::kPagesPerUnit; ++page)
            CRUCIBLE_TEST_ASSERT(kTest, (((pages >> page) & 1U) != 0) == shape.is_page_free(free, page));
        return;
    }
    compare_medium_census(shape, free, slab, alloc::UnitIndex::mask(0));
    compare_medium_census(shape, free, slab, first_unit);
}

// Each single slot and each pair of neighbors, against others that are all free or all taken.  Each unit is
// the first one of some census.
void compare_singles_and_pairs(SlabShape const& shape, bool are_others_free) noexcept {
    std::uint64_t turn = 0;
    auto const compare = [&shape, &turn](FreeSlots const& free) noexcept {
        compare_census(shape, free, alloc::UnitIndex::mask(turn++));
    };
    FreeSlots const others = shape.filled_with(are_others_free);
    compare(others);
    for (std::uint64_t slot = 0; slot < shape.slots; ++slot) {
        FreeSlots const single = with_slot(others, slot, !are_others_free);
        compare(single);
        if (slot + 1 < shape.slots) compare(with_slot(single, slot + 1, !are_others_free));
    }
}

void test_single_slots_and_pairs() {
    for (std::uint32_t number = alloc::kLastSmallClass + 1; number <= alloc::kLastMediumClass; ++number) {
        SlabShape const shape{number};
        compare_singles_and_pairs(shape, false);
        compare_singles_and_pairs(shape, true);
    }
    ::fixy::check::pass(kTest, "  each single slot and each pair of a medium slab: PASSED\n");
}

void test_each_second_slot() {
    for (std::uint32_t number = 1; number <= alloc::kLastMediumClass; ++number) {
        SlabShape const shape{number};
        for (std::uint64_t first = 0; first < 2; ++first) {
            FreeSlots free{};
            for (std::uint64_t slot = first; slot < shape.slots; slot += 2)
                free = with_slot(free, slot, true);
            for (alloc::UnitIndex const unit : core::IndexRange<alloc::kUnitsPerChunk>{})
                compare_census(shape, free, unit);
        }
    }
    ::fixy::check::pass(kTest, "  each second slot of each class: PASSED\n");
}

// The random bitmaps of each class, and their key.
constexpr std::uint64_t kRandomBitmaps = 60;
constexpr std::uint64_t kRandomKey = 0x43454E53ULL;

void test_random_slots() {
    std::uint64_t block = 0;
    auto const draw_word = [&block]() noexcept {
        core::Philox4x32::Counter const words = core::Philox4x32::generate(block++, kRandomKey);
        return std::uint64_t{words.at(core::Index<4>::mask(0))} << 32 | words.at(core::Index<4>::mask(1));
    };
    for (std::uint32_t number = 1; number <= alloc::kLastMediumClass; ++number) {
        SlabShape const shape{number};
        FreeSlots const each = shape.filled_with(true);
        for (std::uint64_t turn = 0; turn < kRandomBitmaps; ++turn) {
            FreeSlots free{};
            for (SlotWord const word : core::IndexRange<alloc::kSlabBitmapWords>{}) {
                if (each.at(word) == 0) continue;
                std::uint64_t slots = draw_word();
                if (turn % 3 == 1) slots &= draw_word() & draw_word();
                if (turn % 3 == 2) slots |= draw_word() | draw_word();
                free.set(word, slots & each.at(word));
            }
            compare_census(shape, free, alloc::UnitIndex::mask(turn));
        }
    }
    ::fixy::check::pass(kTest, "  random bitmaps of each class: PASSED\n");
}

// The doors of a set of the pages of a medium slab: a unit changes alone, and a run crosses words.
void test_page_words() {
    alloc::PageWords pages{};
    pages.add_run(60, 130);
    pages.add_run(130, 130);
    pages.add_run(511, alloc::kPagesPerChunk);
    CRUCIBLE_TEST_ASSERT(kTest, pages.words[0] == alloc::PageBits{std::uint64_t{0xF} << 60});
    CRUCIBLE_TEST_ASSERT(kTest, pages.words[1] == alloc::PageBits{~std::uint64_t{0}});
    CRUCIBLE_TEST_ASSERT(kTest, pages.words[2] == alloc::PageBits{0x3} && pages.words[3] == alloc::PageBits{});
    CRUCIBLE_TEST_ASSERT(kTest, pages.words[7] == alloc::PageBits{std::uint64_t{1} << 63});
    pages.set_unit(alloc::UnitIndex::mask(5), 0x8001);
    CRUCIBLE_TEST_ASSERT(kTest, pages.of_unit(alloc::UnitIndex::mask(5)) == 0x8001);
    CRUCIBLE_TEST_ASSERT(kTest, pages.of_unit(alloc::UnitIndex::mask(4)) == 0xFFFF);
    CRUCIBLE_TEST_ASSERT(kTest, pages.of_unit(alloc::UnitIndex::mask(6)) == 0xFFFF);
    // Only the low 16 bits are pages of the unit.
    pages.set_unit(alloc::UnitIndex::mask(9), 0x18001);
    CRUCIBLE_TEST_ASSERT(kTest, pages.of_unit(alloc::UnitIndex::mask(9)) == 0x8001);
    CRUCIBLE_TEST_ASSERT(kTest, pages.of_unit(alloc::UnitIndex::mask(10)) == 0);
    ::fixy::check::pass(kTest, "  a unit and a run of a set of pages: PASSED\n");
}

// What a step knows of one page.
struct PageFacts final {
    bool is_free = false;
    bool is_aged = false;
    bool is_clean = false;

    [[nodiscard]] bool operator==(PageFacts const&) const noexcept = default;
};
using ChunkFacts = core::FixedArray<PageFacts, alloc::kPagesPerChunk>;

[[nodiscard]] alloc::ChunkPageIndex page_at(std::uint64_t page) noexcept {
    return alloc::ChunkPageIndex::check(page).expect("a page of the chunk");
}

// The kernel of a case: it takes each run, or it refuses each one.
enum class Kernel : std::uint8_t {
    takes,
    refuses,
};

// One slice of a page step, page by page.  It reads the facts from before the slice.  A run goes from a
// page that is due over clean pages to the last page that is due.  A slice with no room for a run ends at
// the unit of that run.  The free pages of each unit before the end are aged, and an answer changes the
// pages of its runs.  A full list gets its answer at once, when the units before the waiting run are aged.
class SliceByPage final {
public:
    SliceByPage(ChunkFacts& facts, std::uint32_t host_pages, Kernel kernel) noexcept
        : facts_{facts}, before_{facts}, kernel_{kernel} {
        for (std::uint64_t page = 0; page < alloc::kPagesPerChunk; ++page)
            before_.set(page_at(page), whole_of(facts, page, host_pages));
    }

    // The unit where the next slice goes on, or kUnitsPerChunk.
    [[nodiscard]] std::uint32_t run(std::uint32_t from, alloc::PageSliceBound left) noexcept {
        aged_up_to_ = from * alloc::kPagesPerUnit;
        PageRun open{};
        for (std::uint32_t page = aged_up_to_; page <= alloc::kPagesPerChunk; ++page) {
            PageFacts const fact = page < alloc::kPagesPerChunk ? before_.at(page_at(page)) : PageFacts{};
            if (fact.is_free && fact.is_clean) continue;
            if (fact.is_free && fact.is_aged) {
                open = PageRun{.first = open.end == 0 ? page : open.first, .end = page + 1};
                continue;
            }
            if (open.end == 0) continue;
            std::uint32_t const unit = open.first / alloc::kPagesPerUnit;
            if (left.runs == 0 || left.pages < open.end - open.first) return end_at(unit);
            --left.runs;
            left.pages -= open.end - open.first;
            if (list_.size() == alloc::kMaxFreeRuns) static_cast<void>(end_at(unit));
            static_cast<void>(list_.append(open).expect("the list has room behind an answer"));
            open = PageRun{};
        }
        return end_at(alloc::kUnitsPerChunk);
    }

private:
    struct PageRun final {
        std::uint32_t first = 0;
        std::uint32_t end = 0;
    };

    // The facts that hold for each page of the page of the host with this page.
    [[nodiscard]] static PageFacts whole_of(ChunkFacts const& facts, std::uint64_t page,
                                            std::uint32_t host_pages) noexcept {
        PageFacts whole{.is_free = true, .is_aged = true, .is_clean = true};
        std::uint64_t const first = page - page % host_pages;
        for (std::uint64_t other = first; other < first + host_pages; ++other) {
            PageFacts const fact = facts.at(page_at(other));
            whole = PageFacts{.is_free = whole.is_free && fact.is_free,
                              .is_aged = whole.is_aged && fact.is_aged,
                              .is_clean = whole.is_clean && fact.is_clean};
        }
        return whole;
    }

    // Ages the free pages up to the unit, reads the answer for the list, and gives the unit.
    std::uint32_t end_at(std::uint32_t unit) noexcept {
        for (; aged_up_to_ < unit * alloc::kPagesPerUnit; ++aged_up_to_) {
            PageFacts fact = facts_.at(page_at(aged_up_to_));
            fact.is_aged = before_.at(page_at(aged_up_to_)).is_free;
            facts_.set(page_at(aged_up_to_), fact);
        }
        while (list_.size() != 0) {
            PageRun const run = list_.take_last().expect("the list holds a run");
            for (std::uint32_t page = run.first; page < run.end; ++page) {
                PageFacts fact = facts_.at(page_at(page));
                if (kernel_ == Kernel::refuses) {
                    fact.is_aged = false;
                } else {
                    fact.is_clean = true;
                }
                facts_.set(page_at(page), fact);
            }
        }
        return unit;
    }

    ChunkFacts& facts_;
    ChunkFacts before_;
    Kernel kernel_;
    std::uint32_t aged_up_to_ = 0;
    core::FixedList<PageRun, alloc::kMaxFreeRuns> list_{};
};

// One medium slab in the heap of the thread.  Each of its slots is taken at the start.
class SlabOfStep final {
public:
    explicit SlabOfStep(SlabShape const& shape) noexcept
        : shape_{shape}, heap_{alloc::claim_thread_heap(kEffect.alloc)} {
        // Twice the slots of a slab fill at least one chunk.  The blocks of the other chunks go back.
        core::FixedList<alloc::AddressWord, 2 * kMostSlots> taken{};
        for (std::uint64_t index = 0; index < 2 * shape.slots; ++index)
            static_cast<void>(taken.append(RawHeap::allocate(kEffect, heap_, shape.size_class)).expect("a block"));
        chunk_ = ~std::uint64_t{0};
        for (alloc::AddressWord const block : taken.view())
            chunk_ = core::min(chunk_, offset_of(block) >> alloc::kChunkShift);
        for (alloc::AddressWord const block : taken.view()) {
            if (offset_of(block) >> alloc::kChunkShift == chunk_) {
                static_cast<void>(blocks_.append(block).expect("a chunk has at most kMostSlots slots"));
            } else {
                RawHeap::release(kEffect, heap_, shape.size_class, block);
            }
        }
        CRUCIBLE_TEST_ASSERT(kTest, blocks_.size() == shape.slots);
        settle();
    }
    SlabOfStep(SlabOfStep const&) = delete("the slab gives its blocks back at its end");
    SlabOfStep& operator=(SlabOfStep const&) = delete("the slab gives its blocks back at its end");
    ~SlabOfStep() {
        for (alloc::AddressWord const block : blocks_.view())
            RawHeap::release(kEffect, heap_, shape_.size_class, block);
        settle();
    }

    // Gives the block of each free slot back, and gives the facts of the pages then.
    [[nodiscard]] ChunkFacts give_free_slots(FreeSlots const& free) noexcept {
        core::FixedList<alloc::AddressWord, kMostSlots> live{};
        for (alloc::AddressWord const block : blocks_.view()) {
            if (is_free(free, (offset_of(block) & (alloc::kChunkBytes - 1)) / shape_.bytes)) {
                RawHeap::release(kEffect, heap_, shape_.size_class, block);
            } else {
                static_cast<void>(live.append(block).expect("no more blocks than before"));
            }
        }
        blocks_ = live;
        heap_.flush_bins();
        ChunkFacts facts{};
        for (std::uint64_t page = 0; page < alloc::kPagesPerChunk; ++page)
            facts.set(page_at(page), PageFacts{.is_free = shape_.is_page_free(free, page)});
        return with_sets(facts);
    }

    [[nodiscard]] alloc::PageCursor run_slice(alloc::PageCursor from, alloc::PageSliceBound bound,
                                              std::uint32_t host_pages) noexcept {
        return RawHeap::step_pages(kEffect, heap_, from, bound,
                                   alloc::HostPage{core::ByteCount{std::size_t{host_pages} * kPageBytes}});
    }

    // The facts with the two sets that the record of the slab holds.  The mark of the slab tells if one of
    // them holds a page.
    [[nodiscard]] ChunkFacts with_sets(ChunkFacts facts) const noexcept {
        RootTesting::with_host_source(kEffect, [this, &facts](alloc::ChunkSource& source) noexcept {
            alloc::HeapId const self = alloc::heap_of(heap_.self()).expect("a claimed heap has the entry of a heap");
            alloc::AddressWord const first{window_base() + (chunk_ << alloc::kChunkShift)};
            alloc::OwnedChunk const chunk =
                alloc::OwnedChunk::check(heap_.chunk_map(), first, alloc::AddressWord{window_base()}, self)
                    .expect("the heap owns the chunk of its blocks");
            alloc::SlabBuilt const built =
                alloc::ChunkVoucher::slab_of(source.chunk_view(), alloc::ChunkVoucher::chunk_of(chunk),
                                             alloc::UnitIndex::mask(0))
                    .expect("the chunk holds a medium slab");
            auto const slab = source.slab_view().at(built);
            alloc::PageWords const aged = slab->medium_pages(alloc::PageSet::aged);
            alloc::PageWords const clean = slab->medium_pages(alloc::PageSet::clean);
            bool has_marks = false;
            for (std::uint64_t page = 0; page < alloc::kPagesPerChunk; ++page) {
                alloc::UnitIndex const unit = alloc::UnitIndex::mask(page / alloc::kPagesPerUnit);
                std::uint64_t const place = page % alloc::kPagesPerUnit;
                PageFacts fact = facts.at(page_at(page));
                fact.is_aged = ((aged.of_unit(unit) >> place) & 1U) != 0;
                fact.is_clean = ((clean.of_unit(unit) >> place) & 1U) != 0;
                has_marks = has_marks || fact.is_aged || fact.is_clean;
                facts.set(page_at(page), fact);
            }
            CRUCIBLE_TEST_ASSERT(kTest, slab->has_page_marks() == has_marks);
        });
        return facts;
    }

    // True when the cursor stands in the chunk at the unit, or when it has no rest for the end of the chunk.
    [[nodiscard]] bool is_at(alloc::PageCursor cursor, std::uint32_t unit) const noexcept {
        if (unit == alloc::kUnitsPerChunk) return !cursor.has_rest();
        return cursor.has_rest() && cursor.chunk().raw() == chunk_ && cursor.unit() == unit;
    }

private:
    // The slots of the smallest medium class.
    static constexpr std::size_t kMostSlots = 204;

    [[nodiscard]] static std::uint64_t window_base() noexcept {
        return static_cast<std::uint64_t>(alloc::alloc_root_.window(alloc::kHostWindow).base());
    }
    [[nodiscard]] static std::uint64_t offset_of(alloc::AddressWord block) noexcept {
        return static_cast<std::uint64_t>(block) - window_base();
    }
    // Leaves no free page of the heap with a step to come.
    void settle() noexcept {
        heap_.flush_bins();
        for (int step = 0; step < 3; ++step)
            CRUCIBLE_TEST_ASSERT(kTest, !run_slice(alloc::PageCursor{}, alloc::kWholePageStep, 1).has_rest());
    }

    SlabShape shape_;
    alloc::HeapState& heap_;
    std::uint64_t chunk_ = 0;
    core::FixedList<alloc::AddressWord, kMostSlots> blocks_{};
};

// Each slice of one step, beside the slices page by page.
void compare_step(SlabOfStep& slab, ChunkFacts& facts, alloc::PageSliceBound bound, std::uint32_t host_pages,
                  Kernel kernel) noexcept {
    alloc::PageCursor cursor{};
    std::uint32_t unit = 0;
    while (unit != alloc::kUnitsPerChunk) {
        cursor = slab.run_slice(cursor, bound, host_pages);
        unit = SliceByPage{facts, host_pages, kernel}.run(unit, bound);
        CRUCIBLE_TEST_ASSERT(kTest, slab.is_at(cursor, unit));
        CRUCIBLE_TEST_ASSERT(kTest, slab.with_sets(facts) == facts);
    }
}

void set_kernel(Kernel kernel) noexcept {
    RootTesting::with_host_source(kEffect, [kernel](alloc::ChunkSource& source) noexcept {
        if (kernel == Kernel::refuses) {
            ::fixy::pages::refuse_decommits(kTest, source);
        } else {
            ::fixy::pages::admit_decommits(kTest, source);
        }
    });
}

// The first step ages the free pages, the second one gives them to the kernel, and the third one goes on
// with the answers of the second one.
void compare_steps(SlabShape const& shape, FreeSlots const& free, alloc::PageSliceBound bound, std::uint32_t host_pages,
                   Kernel kernel) noexcept {
    SlabOfStep slab{shape};
    ChunkFacts facts = slab.give_free_slots(free);
    compare_step(slab, facts, alloc::kWholePageStep, host_pages, Kernel::takes);
    set_kernel(kernel);
    compare_step(slab, facts, bound, host_pages, kernel);
    set_kernel(Kernel::takes);
    compare_step(slab, facts, bound, host_pages, Kernel::takes);
}

[[nodiscard]] alloc::PageSliceBound bound_of(std::uint32_t runs, std::uint32_t pages) noexcept {
    return alloc::PageSliceBound{.map_entries = alloc::kWholePageStep.map_entries,
                                 .chunks = alloc::kWholePageStep.chunks,
                                 .runs = runs,
                                 .pages = pages};
}

// Slots of 10 KiB, 14 KiB and 64 KiB, with one slot of two, of three and of four taken.  With slots of
// 10 KiB, a run crosses the end of a unit, and a full list has a run in the unit of the run that waits.
void test_slices_of_a_step() {
    core::FixedArray<alloc::PageSliceBound, 3> const bounds{bound_of(1, 512), bound_of(3, 520), alloc::kWholePageStep};
    core::FixedArray<std::uint32_t, 3> const classes{33U, 35U, 44U};
    for (std::uint32_t const number : classes) {
        SlabShape const shape{number};
        for (std::uint64_t period = 2; period <= 4; ++period) {
            FreeSlots free{};
            for (std::uint64_t slot = 0; slot < shape.slots; ++slot)
                free = with_slot(free, slot, slot % period != 1);
            for (alloc::PageSliceBound const& bound : bounds) {
                compare_steps(shape, free, bound, 1, Kernel::takes);
                compare_steps(shape, free, bound, 1, Kernel::refuses);
                compare_steps(shape, free, bound, 16, Kernel::refuses);
            }
        }
    }
    ::fixy::check::pass(kTest, "  slices of a step page by page: PASSED\n");
}

}  // namespace

int main() {
    test_page_words();
    test_single_slots_and_pairs();
    test_each_second_slot();
    test_random_slots();
    test_slices_of_a_step();
    ::fixy::check::pass(kTest, "test_alloc_page_census: all tests passed\n");
    return 0;
}
