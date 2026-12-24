// The heap state of foundation/alloc/HeapState.h through its engine doors:
// the bins, the refill from the bitmaps, the flush to them, and the census.
//
//   - Each class of the heap, 1 to 64: three bins and one block more of
//     allocations, then the releases in the order of the stack.  The census
//     after each step agrees with the blocks of the test and of the bins,
//     each slab is in the slab heap of its state, each bitmap agrees with its
//     free count, and the runs of each chunk of large runs agree with its
//     unit map.
//   - The same, with the releases in the order of the allocations.
//   - A Philox order of allocations and releases over the classes 1 to 52.
//   - After each sequence, a flush of the bins leaves each slab empty and in
//     an empty slab heap, and no chunk of the heap holds a taken slot.
//   - The Philox sequence on the fresh heaps of two threads gives the same
//     class, the same ordinal of the chunk in the heap, and the same offset in
//     the chunk for each block.
//   - The first allocation of a new thread claims its heap through the
//     sentinel.
//   - A flush of a run whose blocks of two slabs alternate, and of a run
//     whose blocks alternate between two words of a bitmap, keeps each
//     bitmap sound.
//   - A census runs in a loop while a second thread claims chunks for its
//     own heap.  Under ThreadSanitizer, no read of an owner entry races
//     with its write.
//   - On aarch64, a block with a tag byte goes back through the raw release
//     and the ambient free, and the flush takes it.
//   - In a child process, each with releases after the bad one that fill the
//     bin and force a flush with the bad address in its older half: a second
//     release of one block dies, also with a block of a second slab between
//     the two releases, a release of an address inside a block dies, a
//     release with the wrong class dies, a release of a block of another heap
//     dies, a release of an address outside the window dies, and a release of
//     an address past the last slot of a slab dies.
//   - The same releases, apart from the last one, die in a flush whose blocks
//     of two slabs alternate, so the flush takes each block in a step.

#include <foundation/alloc/ChunkMap.h>
#include <foundation/alloc/HeapState.h>
#include <foundation/alloc/Layout.h>
#include <foundation/alloc/Root.h>
#include <foundation/heap/RawHeap.h>

#include <fixy/Core.h>
#include <fixy/Ctx.h>
#include <fixy/check/Check.h>
#include <fixy/os/ThreadTasks.h>
#include <foundation/Platform.h>
#include <foundation/core/Atomic.h>
#include <foundation/core/Philox.h>
#include <foundation/effects/Effect.h>

#include <cstddef>
#include <cstdint>

namespace {

namespace alloc = ::foundation::alloc;
namespace core = ::foundation::core;

using ::fixy::TestRunnerCtx;
using ::fixy::check::expect_dies;
using ::fixy::check::pass;

// The allocation capability of the test, for each claim of a heap.
[[nodiscard]] ::foundation::core::Alloc grant_alloc() noexcept { return ::foundation::effects::testing::test().alloc; }

// The raw doors of the engine for the test (foundation/heap/RawHeap.h).
[[nodiscard]] alloc::AddressWord allocate_raw(alloc::HeapState& heap, alloc::SizeClass size_class) noexcept {
    return ::foundation::heap::RawHeap::allocate(::foundation::effects::testing::test(), heap, size_class);
}
void release_raw(alloc::HeapState& heap, alloc::SizeClass size_class, alloc::AddressWord block) noexcept {
    ::foundation::heap::RawHeap::release(::foundation::effects::testing::test(), heap, size_class, block);
}
#if defined(__aarch64__)
void release_any_raw(alloc::HeapState& heap, alloc::SizeClass size_class, alloc::AddressWord block) noexcept {
    ::foundation::heap::RawHeap::release_any(::foundation::effects::testing::test(), heap, size_class, block);
}
#endif

// The blocks that a test holds at one time, the steps of the Philox
// sequence, and its key.
constexpr std::size_t kMostHeld = 4096;
constexpr std::size_t kSteps = 12000;
constexpr std::uint64_t kSequenceKey = 0x48454150535441ULL;
// The chunks of a heap that the ordinals of a trace count.
constexpr std::size_t kMostChunks = 256;

using HeldIndex = core::Index<kMostHeld>;
using ChunkOrdinal = core::Index<kMostChunks>;

// The class of the number value, which the test keeps in 1 to 64.
[[nodiscard]] alloc::SizeClass class_of(std::uint32_t value) noexcept {
    return alloc::SizeClass::check(core::narrow<std::uint8_t>(value).expect("a class of the test fits a byte"))
        .expect("a class of the test lies in 1 to 64");
}

[[nodiscard]] std::uint32_t draw_of(std::size_t index) noexcept {
    core::Philox4x32::Counter const words = core::Philox4x32::generate(std::uint64_t{index / 4}, kSequenceKey);
    return words.at(core::Index<4>::check(index % 4).expect("a word of a block lies below 4"));
}

// The blocks that a test holds, with the numbers of their classes.  A test
// keeps them in a Box, whose storage can come from the heap under test, and
// the census would count it.  So the notes are larger than each slot, and
// their storage is a span of its own.
struct Held {
    core::FixedArray<alloc::AddressWord, kMostHeld> blocks{};
    core::FixedArray<std::uint8_t, kMostHeld> classes{};
    std::size_t count = 0;
    core::FixedArray<std::uint8_t, alloc::kLargestSlotBytes> more_than_a_slot{};
};

[[nodiscard]] HeldIndex held_at(std::size_t raw) noexcept {
    return HeldIndex::check(raw).expect("a held block lies below kMostHeld");
}

// True when the census agrees with the blocks of the test and of the bins,
// each slab is in the slab heap of its state, each bitmap is sound, and the
// runs and the unit map of each chunk of large runs agree.
[[nodiscard]] bool is_census_sound(alloc::HeapState const& heap, core::ElementCount held) noexcept {
    alloc::HeapCensus const census = heap.census();
    return census.taken_slots().raw() == held.raw() + census.binned_blocks().raw()
        && census.empty_slabs().raw() == census.empty_heap_slabs().raw()
        && census.partial_slabs().raw() == census.partial_heap_slabs().raw()
        && census.slabs().raw() == census.empty_slabs().raw() + census.partial_slabs().raw() + census.full_slabs().raw()
        && census.slabs_with_wrong_bitmap().raw() == 0 && census.large_chunks_with_wrong_map().raw() == 0
        && census.large_heap_chunks().raw() == census.large_chunks_with_free_units().raw();
}

// True when a flush of the bins leaves each slab empty and in an empty slab
// heap, and no chunk with a taken slot.
[[nodiscard]] bool is_empty_after_flush(alloc::HeapState& heap) noexcept {
    heap.flush_bins();
    alloc::HeapCensus const census = heap.census();
    return census.taken_slots().raw() == 0 && census.binned_blocks().raw() == 0
        && census.empty_slabs().raw() == census.slabs().raw() && census.empty_heap_slabs().raw() == census.slabs().raw()
        && census.partial_heap_slabs().raw() == 0 && census.chunks_with_taken_slots().raw() == 0
        && census.slabs_with_wrong_bitmap().raw() == 0 && census.chunks().raw() != 0;
}

// The order of the releases of one class.
enum class ReleaseOrder : std::uint8_t {
    stack,
    allocation,
};

// Each class of the heap, the slabs and the large runs: three bins and one
// block more of allocations, then the releases in the order, with the census
// after each step.
[[nodiscard]] bool run_each_class(alloc::HeapState& heap, Held& held, ReleaseOrder order) noexcept {
    bool is_sound = true;
    for (std::uint32_t value = 1; value <= alloc::kSizeClassCount; ++value) {
        alloc::SizeClass const size_class = class_of(value);
        std::size_t const blocks = 3 * std::size_t{alloc::bin_capacity(size_class)} + 1;
        for (std::size_t step = 0; step < blocks; ++step) {
            alloc::AddressWord const block = allocate_raw(heap, size_class);
            held.blocks.set(held_at(step), block);
            is_sound = is_sound && is_census_sound(heap, core::ElementCount{step + 1});
        }
        for (std::size_t step = 0; step < blocks; ++step) {
            std::size_t const position = order == ReleaseOrder::stack ? blocks - 1 - step : step;
            release_raw(heap, size_class, held.blocks.at(held_at(position)));
            is_sound = is_sound && is_census_sound(heap, core::ElementCount{blocks - 1 - step});
        }
    }
    return is_sound;
}

// The trace of a Philox sequence: a hash of the class, the ordinal of the
// chunk in the heap and the offset in the chunk of each block, and the facts
// of the census.
// The FNV-1a hash of the words of a trace.
struct TraceHash {
    std::uint64_t value = 0xcbf29ce484222325ULL;

    void add(std::uint64_t word) noexcept { value = (value ^ word) * 0x100000001b3ULL; }
};

struct Trace {
    TraceHash hash{};
    std::size_t allocations = 0;
    bool is_sound = true;
};

// The ordinals of the chunks of a heap, in the order of their first block.
struct Ordinals {
    core::FixedArray<std::uint32_t, kMostChunks> chunks{};
    std::size_t count = 0;

    [[nodiscard]] std::size_t ordinal_of(alloc::ChunkIndex chunk) noexcept {
        for (std::size_t raw = 0; raw < count; ++raw) {
            if (chunks.at(ChunkOrdinal::check(raw).expect("an ordinal below the count")) == chunk.raw()) return raw;
        }
        chunks.set(ChunkOrdinal::check(count).expect("a heap of the test takes at most kMostChunks chunks"),
                   chunk.raw());
        return count++;
    }
};

// A Philox order of allocations and releases over the classes 1 to 52 on a
// heap, with the census after each step, and the release of each block at
// the end.
[[nodiscard]] Trace run_sequence(alloc::HeapState& heap, Held& held) noexcept {
    Trace trace{};
    Ordinals ordinals{};
    auto const base = static_cast<std::uint64_t>(alloc::alloc_root_.window(alloc::kHostWindow).base());
    for (std::size_t step = 0; step < kSteps; ++step) {
        std::uint32_t const word = draw_of(step);
        bool const should_allocate = held.count == 0 || ((word & 3) != 0 && held.count < kMostHeld);
        if (should_allocate) {
            // The classes to 128 bytes come more often, as in a real load.
            std::uint32_t const value = (word & 4) != 0 ? 1 + ((word >> 8) % 8) : 1 + ((word >> 8) % 52);
            alloc::SizeClass const size_class = class_of(value);
            alloc::AddressWord const block = allocate_raw(heap, size_class);
            held.blocks.set(held_at(held.count), block);
            held.classes.set(held_at(held.count), size_class.number);
            ++held.count;
            std::uint64_t const offset = static_cast<std::uint64_t>(block) - base;
            std::size_t const ordinal =
                ordinals.ordinal_of(alloc::ChunkIndex{static_cast<std::uint32_t>(offset >> alloc::kChunkShift)});
            trace.hash.add(value);
            trace.hash.add(ordinal);
            trace.hash.add(offset & (alloc::kChunkBytes - 1));
            ++trace.allocations;
        } else {
            std::size_t const position = (word >> 8) % held.count;
            HeldIndex const last = held_at(held.count - 1);
            release_raw(heap, class_of(held.classes.at(held_at(position))), held.blocks.at(held_at(position)));
            alloc::AddressWord const last_block = held.blocks.at(last);
            std::uint8_t const last_class = held.classes.at(last);
            held.blocks.set(held_at(position), last_block);
            held.classes.set(held_at(position), last_class);
            --held.count;
        }
        trace.is_sound = trace.is_sound && is_census_sound(heap, core::ElementCount{held.count});
    }
    while (held.count != 0) {
        HeldIndex const last = held_at(held.count - 1);
        release_raw(heap, class_of(held.classes.at(last)), held.blocks.at(last));
        --held.count;
    }
    trace.is_sound =
        trace.is_sound && is_census_sound(heap, core::ElementCount{std::size_t{0}}) && is_empty_after_flush(heap);
    return trace;
}

// The value of body, which runs on a second thread that the call joins.
template <class Body>
[[nodiscard]] auto on_other_thread(Body body) {
    ::fixy::BgLoadCtx const bg{::foundation::effects::testing::bg()};
    auto const values = ::fixy::thread::run_joined(bg, ::fixy::thread::ThreadOptions{}, std::move(body))
                            .expect("the host starts the thread of the test");
    return values.at(::fixy::index<0>());
}

// Each test holds its blocks in a Box, and writes them in the frame
// with_mut(std::move(held), body) of the Box.  A body claims the heap of its
// thread itself, so it captures no heap.

void each_class_in_both_orders(TestRunnerCtx const& test) {
    core::Box<Held> held = core::mint_box<Held>(::foundation::effects::testing::test().alloc);
    held = core::with_mut(std::move(held), [&test](Held& scratch) noexcept {
        alloc::HeapState& heap = alloc::claim_thread_heap(grant_alloc());
        CRUCIBLE_TEST_ASSERT(test, run_each_class(heap, scratch, ReleaseOrder::stack));
        CRUCIBLE_TEST_ASSERT(test, is_empty_after_flush(heap));
        CRUCIBLE_TEST_ASSERT(test, run_each_class(heap, scratch, ReleaseOrder::allocation));
        CRUCIBLE_TEST_ASSERT(test, is_empty_after_flush(heap));
    });
    pass(test, "  each_class_in_both_orders: PASSED\n");
}

void sequence_is_the_same_on_two_heaps(TestRunnerCtx const& test) {
    auto const run_on_fresh_heap = [] noexcept {
        core::Box<Held> held = core::mint_box<Held>(::foundation::effects::testing::test().alloc);
        [[maybe_unused]] auto [trace, scratch] = core::with_mut(std::move(held), [](Held& blocks) noexcept {
            bool const was_sentinel = alloc::is_sentinel(alloc::current_heap());
            Trace run = run_sequence(alloc::claim_thread_heap(grant_alloc()), blocks);
            run.is_sound = run.is_sound && was_sentinel;
            return run;
        });
        return trace;
    };
    Trace const first = on_other_thread(run_on_fresh_heap);
    Trace const second = on_other_thread(run_on_fresh_heap);
    CRUCIBLE_TEST_ASSERT(test, first.is_sound && second.is_sound);
    CRUCIBLE_TEST_ASSERT(test, first.allocations > kSteps / 2 && first.allocations == second.allocations);
    CRUCIBLE_TEST_ASSERT(test, first.hash.value == second.hash.value);
    pass(test, "  sequence_is_the_same_on_two_heaps: PASSED\n");
}

void first_allocation_claims_through_the_sentinel(TestRunnerCtx const& test) {
    bool const is_claimed = on_other_thread([] noexcept {
        bool const was_sentinel = alloc::is_sentinel(alloc::current_heap());
        alloc::AddressWord const block = allocate_raw(alloc::current_heap(), class_of(3));
        alloc::HeapState& heap = alloc::current_heap();
        bool const has_heap = !alloc::is_sentinel(heap) && heap.chunk_map().owner_of(block) == heap.self();
        release_raw(heap, class_of(3), block);
        return was_sentinel && has_heap && is_census_sound(heap, core::ElementCount{std::size_t{0}});
    });
    CRUCIBLE_TEST_ASSERT(test, is_claimed);
    pass(test, "  first_allocation_claims_through_the_sentinel: PASSED\n");
}

// The blocks of the class 8 in two slabs of 512 slots: the test takes 1024
// blocks, so the first 512 lie in one slab and the next 512 in the next one.
constexpr std::size_t kTwoSlabBlocks = 1024;
constexpr std::size_t kSlotsOfClassEight = 512;

// Takes kTwoSlabBlocks blocks of the class 8 into HELD, and then gives the
// blocks of the bins back to their slabs, so each bin is empty.
void take_two_slabs(alloc::HeapState& heap, Held& held) noexcept {
    for (std::size_t position = 0; position < kTwoSlabBlocks; ++position) {
        alloc::AddressWord const block = allocate_raw(heap, class_of(8));
        held.blocks.set(held_at(position), block);
    }
    heap.flush_bins();
}

// True when two blocks lie in two units of the window.
[[nodiscard]] bool are_in_two_units(alloc::AddressWord first, alloc::AddressWord second) noexcept {
    return (static_cast<std::uint64_t>(first) >> alloc::kUnitShift)
        != (static_cast<std::uint64_t>(second) >> alloc::kUnitShift);
}

// A flush of a run whose blocks of two slabs alternate, and a flush of a run
// whose blocks of one slab alternate between two words of the bitmap.  The
// census after each release agrees with the blocks, and each bitmap agrees
// with its free count and its summary word.
void flush_takes_each_slab_and_each_word(TestRunnerCtx const& test) {
    bool const is_sound = on_other_thread([] noexcept {
        core::Box<Held> held = core::mint_box<Held>(::foundation::effects::testing::test().alloc);
        [[maybe_unused]] auto [sound_run, scratch] = core::with_mut(std::move(held), [](Held& blocks) noexcept {
            alloc::HeapState& heap = alloc::claim_thread_heap(grant_alloc());
            take_two_slabs(heap, blocks);
            bool sound = are_in_two_units(blocks.blocks.at(held_at(0)), blocks.blocks.at(held_at(kSlotsOfClassEight)));
            std::size_t live = kTwoSlabBlocks;
            for (std::size_t step = 0; step < kSlotsOfClassEight; ++step) {
                release_raw(heap, class_of(8), blocks.blocks.at(held_at(step)));
                release_raw(heap, class_of(8), blocks.blocks.at(held_at(kSlotsOfClassEight + step)));
                live -= 2;
                sound = sound && is_census_sound(heap, core::ElementCount{live});
            }
            sound = sound && is_empty_after_flush(heap);
            // The class 1 has 64 slots in each word of its bitmap, so the
            // blocks 0 and 64 of a fresh slab lie in two words.
            for (std::size_t position = 0; position < 128; ++position) {
                alloc::AddressWord const block = allocate_raw(heap, class_of(1));
                blocks.blocks.set(held_at(position), block);
            }
            heap.flush_bins();
            live = 128;
            for (std::size_t step = 0; step < 64; ++step) {
                release_raw(heap, class_of(1), blocks.blocks.at(held_at(step)));
                release_raw(heap, class_of(1), blocks.blocks.at(held_at(64 + step)));
                live -= 2;
                sound = sound && is_census_sound(heap, core::ElementCount{live});
            }
            return sound && is_empty_after_flush(heap);
        });
        return sound_run;
    });
    CRUCIBLE_TEST_ASSERT(test, is_sound);
    pass(test, "  flush_takes_each_slab_and_each_word: PASSED\n");
}

// The releases after a bad release into an empty bin: the blocks of the
// class at the positions FIRST to the capacity.  The bad word and the
// capacity - 1 words after it fill the bin, and the next release forces the
// flush, with the bad word as the oldest word of its older half.
void fill_and_flush(alloc::HeapState& heap, alloc::SizeClass size_class, Held const& held, HeldIndex first) noexcept {
    std::size_t const capacity = alloc::bin_capacity(size_class);
    for (std::size_t position = first.raw(); position <= capacity; ++position) {
        release_raw(heap, size_class, held.blocks.at(held_at(position)));
    }
}

// Takes capacity + 1 blocks of the class into HELD from position 0, and then
// gives the blocks of the bins back to their slabs, so each bin is empty.
void take_blocks(alloc::HeapState& heap, alloc::SizeClass size_class, Held& held) noexcept {
    std::size_t const capacity = alloc::bin_capacity(size_class);
    for (std::size_t position = 0; position <= capacity; ++position) {
        alloc::AddressWord const block = allocate_raw(heap, size_class);
        held.blocks.set(held_at(position), block);
    }
    heap.flush_bins();
}

// The first address past the last slot of the slab of a block of a small class.
[[nodiscard]] alloc::AddressWord past_the_last_slot(alloc::AddressWord block, alloc::SizeClass size_class) noexcept {
    std::uint64_t const slab_start = static_cast<std::uint64_t>(block) & ~std::uint64_t{alloc::kSlabUnitBytes - 1};
    return alloc::AddressWord{slab_start + alloc::slab_slots(size_class) * alloc::slot_bytes(size_class).raw()};
}

// The blocks of the largest class that the claiming thread takes: each one is
// a run of a chunk that the heap of the thread claims in the window.
constexpr std::size_t kClaimBlocks = 24;

// The steps of the test of the census beside a claim.
enum class CensusStep : std::uint32_t {
    start,
    counting,
    claimed,
};

// A census reads the owner entry of each claimed chunk of the window, also a
// chunk that another heap claims at the same time.  One thread counts its
// heap in a loop while a second thread claims chunks for its own heap.  Under
// ThreadSanitizer, a plain store of an entry beside a plain load is a
// reported race, so this test fails there when an entry is no atomic cell.
void census_beside_a_claim_of_chunks(TestRunnerCtx const& test) {
    core::Atomic<CensusStep> step{CensusStep::start};
    std::size_t counts = 0;
    bool is_sound = false;
    auto counting = [&step, &counts, &is_sound]() noexcept {
        alloc::HeapState& heap = alloc::claim_thread_heap(grant_alloc());
        alloc::AddressWord const block = allocate_raw(heap, class_of(2));
        step.store_release(CensusStep::counting);
        bool is_each_sound = true;
        while (step.load_acquire() != CensusStep::claimed) {
            is_each_sound = is_each_sound && heap.census().chunks().raw() != 0;
            ++counts;
        }
        release_raw(heap, class_of(2), block);
        is_sound = is_each_sound;
    };
    auto claiming = [&step]() noexcept {
        while (step.load_acquire() != CensusStep::counting) {
            CRUCIBLE_SPIN_PAUSE;
        }
        alloc::HeapState& heap = alloc::claim_thread_heap(grant_alloc());
        core::FixedArray<alloc::AddressWord, kClaimBlocks> blocks{};
        for (core::Index<kClaimBlocks> const index : core::IndexRange<kClaimBlocks>{}) {
            blocks.set(index, allocate_raw(heap, class_of(alloc::kSizeClassCount)));
        }
        for (core::Index<kClaimBlocks> const index : core::IndexRange<kClaimBlocks>{}) {
            release_raw(heap, class_of(alloc::kSizeClassCount), blocks.at(index));
        }
        step.store_release(CensusStep::claimed);
    };
    ::fixy::thread::run_joined_raw_probe(
        ::fixy::BgLoadCtx{::foundation::effects::testing::bg()}, TestRunnerCtx{::foundation::effects::testing::test()},
        "the step and the counts under test are the state of the run", ::fixy::thread::ThreadOptions{},
        static_cast<decltype(counting)&&>(counting), static_cast<decltype(claiming)&&>(claiming))
        .expect("the thread door starts the counting thread and the claiming thread");
    CRUCIBLE_TEST_ASSERT(test, is_sound && counts != 0);
    pass(test, "  census_beside_a_claim_of_chunks: PASSED\n");
}

// A block of the heap with a tag byte, as MTE and HWASan give on aarch64,
// goes back through the raw release and the ambient free, and the flush
// takes each word as the block of the heap.  x86-64 has no tag byte: a
// tagged address faults there, and the window test refuses it.
void tagged_block_goes_back_to_its_heap(TestRunnerCtx const& test) {
#if defined(__aarch64__)
    bool const is_home = on_other_thread([] noexcept {
        alloc::HeapState& heap = alloc::claim_thread_heap(grant_alloc());
        constexpr std::uint64_t kTag = std::uint64_t{0x2A} << 56;
        alloc::AddressWord const first = allocate_raw(heap, class_of(2));
        alloc::AddressWord const second = allocate_raw(heap, class_of(2));
        release_raw(heap, class_of(2), alloc::AddressWord{static_cast<std::uint64_t>(first) | kTag});
        release_any_raw(heap, class_of(2), alloc::AddressWord{static_cast<std::uint64_t>(second) | kTag});
        return is_empty_after_flush(heap);
    });
    CRUCIBLE_TEST_ASSERT(test, is_home);
#endif
    pass(test, "  tagged_block_goes_back_to_its_heap: PASSED\n");
}

void bad_releases_die_at_the_flush(TestRunnerCtx const& test) {
    // A second release of one block: the two words of the block are the two
    // oldest words of the full bin.
    expect_dies(
        test,
        [] noexcept {
            core::Box<Held> held = core::mint_box<Held>(::foundation::effects::testing::test().alloc);
            held = core::with_mut(std::move(held), [](Held& blocks) noexcept {
                alloc::HeapState& heap = alloc::claim_thread_heap(grant_alloc());
                alloc::SizeClass const size_class = class_of(1);
                take_blocks(heap, size_class, blocks);
                release_raw(heap, size_class, blocks.blocks.at(held_at(0)));
                fill_and_flush(heap, size_class, blocks, held_at(0));
            });
        },
        "a double free");
    // A second release of a block whose first release an earlier flush gave back:
    // the bit of its slot is set before the run.
    expect_dies(
        test,
        [] noexcept {
            core::Box<Held> held = core::mint_box<Held>(::foundation::effects::testing::test().alloc);
            held = core::with_mut(std::move(held), [](Held& blocks) noexcept {
                alloc::HeapState& heap = alloc::claim_thread_heap(grant_alloc());
                alloc::SizeClass const size_class = class_of(1);
                take_blocks(heap, size_class, blocks);
                release_raw(heap, size_class, blocks.blocks.at(held_at(0)));
                heap.flush_bins();
                fill_and_flush(heap, size_class, blocks, held_at(0));
            });
        },
        "a double free");
    // A second release of one block, with a block of another word of the bitmap
    // between the two releases.  The class 1 has 64 slots in each word, so the
    // blocks 0 and 64 of a fresh slab lie in two words.  One stretch then opens
    // the word of the block 0 two times, and the second copy finds the bit that
    // the first one wrote.
    expect_dies(
        test,
        [] noexcept {
            core::Box<Held> held = core::mint_box<Held>(::foundation::effects::testing::test().alloc);
            held = core::with_mut(std::move(held), [](Held& blocks) noexcept {
                alloc::HeapState& heap = alloc::claim_thread_heap(grant_alloc());
                alloc::SizeClass const size_class = class_of(1);
                take_blocks(heap, size_class, blocks);
                release_raw(heap, size_class, blocks.blocks.at(held_at(0)));
                release_raw(heap, size_class, blocks.blocks.at(held_at(64)));
                release_raw(heap, size_class, blocks.blocks.at(held_at(0)));
                fill_and_flush(heap, size_class, blocks, held_at(1));
            });
        },
        "a double free");
    // A release of an address 16 bytes inside a block of 32 bytes.
    expect_dies(
        test,
        [] noexcept {
            core::Box<Held> held = core::mint_box<Held>(::foundation::effects::testing::test().alloc);
            held = core::with_mut(std::move(held), [](Held& blocks) noexcept {
                alloc::HeapState& heap = alloc::claim_thread_heap(grant_alloc());
                alloc::SizeClass const size_class = class_of(2);
                take_blocks(heap, size_class, blocks);
                auto const inside = static_cast<std::uint64_t>(blocks.blocks.at(held_at(0))) + 16;
                release_raw(heap, size_class, alloc::AddressWord{inside});
                fill_and_flush(heap, size_class, blocks, held_at(1));
            });
        },
        "which is not the first byte of a slot");
    // A release of a block of the class 1 into the bin of the class 2.
    expect_dies(
        test,
        [] noexcept {
            core::Box<Held> held = core::mint_box<Held>(::foundation::effects::testing::test().alloc);
            held = core::with_mut(std::move(held), [](Held& blocks) noexcept {
                alloc::HeapState& heap = alloc::claim_thread_heap(grant_alloc());
                alloc::SizeClass const size_class = class_of(2);
                take_blocks(heap, size_class, blocks);
                alloc::AddressWord const other = allocate_raw(heap, class_of(1));
                release_raw(heap, size_class, other);
                fill_and_flush(heap, size_class, blocks, held_at(1));
            });
        },
        "and its slab holds the class 1");
    // A second release of one block, with a block of a second slab between
    // the two releases.  The other blocks of the run lie in the second slab, so
    // the flush takes them as one stretch, and then each copy as a stretch of
    // its own.  The second copy finds the bit of the first one in the bitmap.
    expect_dies(
        test,
        [] noexcept {
            core::Box<Held> held = core::mint_box<Held>(::foundation::effects::testing::test().alloc);
            held = core::with_mut(std::move(held), [](Held& blocks) noexcept {
                alloc::HeapState& heap = alloc::claim_thread_heap(grant_alloc());
                take_two_slabs(heap, blocks);
                release_raw(heap, class_of(8), blocks.blocks.at(held_at(0)));
                release_raw(heap, class_of(8), blocks.blocks.at(held_at(kSlotsOfClassEight)));
                release_raw(heap, class_of(8), blocks.blocks.at(held_at(0)));
                std::size_t const capacity = alloc::bin_capacity(class_of(8));
                for (std::size_t position = 1; position <= capacity - 2; ++position) {
                    release_raw(heap, class_of(8), blocks.blocks.at(held_at(kSlotsOfClassEight + position)));
                }
            });
        },
        "a double free");
    // A release of a block of the heap of a second thread: its chunk has
    // another owner.
    expect_dies(
        test,
        [] noexcept {
            core::Box<Held> held = core::mint_box<Held>(::foundation::effects::testing::test().alloc);
            held = core::with_mut(std::move(held), [](Held& blocks) noexcept {
                alloc::HeapState& heap = alloc::claim_thread_heap(grant_alloc());
                alloc::SizeClass const size_class = class_of(2);
                take_blocks(heap, size_class, blocks);
                alloc::AddressWord const foreign = on_other_thread(
                    [] noexcept { return allocate_raw(alloc::claim_thread_heap(grant_alloc()), class_of(2)); });
                release_raw(heap, size_class, foreign);
                fill_and_flush(heap, size_class, blocks, held_at(1));
            });
        },
        "and its chunk has the owner");
    // A release of an address outside the window of the heap.
    expect_dies(
        test,
        [] noexcept {
            core::Box<Held> held = core::mint_box<Held>(::foundation::effects::testing::test().alloc);
            held = core::with_mut(std::move(held), [](Held& blocks) noexcept {
                alloc::HeapState& heap = alloc::claim_thread_heap(grant_alloc());
                alloc::SizeClass const size_class = class_of(2);
                take_blocks(heap, size_class, blocks);
                release_raw(heap, size_class, alloc::AddressWord{std::uint64_t{4096}});
                fill_and_flush(heap, size_class, blocks, held_at(1));
            });
        },
        "and the address is outside the window");
    // A release of an address past the last slot of a slab.  The class 9 has 409
    // slots of 160 bytes in 64 KiB, so 96 bytes of the slab lie in no slot.
    expect_dies(
        test,
        [] noexcept {
            core::Box<Held> held = core::mint_box<Held>(::foundation::effects::testing::test().alloc);
            held = core::with_mut(std::move(held), [](Held& blocks) noexcept {
                alloc::HeapState& heap = alloc::claim_thread_heap(grant_alloc());
                alloc::SizeClass const size_class = class_of(9);
                take_blocks(heap, size_class, blocks);
                release_raw(heap, size_class, past_the_last_slot(blocks.blocks.at(held_at(0)), size_class));
                fill_and_flush(heap, size_class, blocks, held_at(1));
            });
        },
        "which is not the first byte of a slot");
    pass(test, "  bad_releases_die_at_the_flush: PASSED\n");
}

// Runs body in a child process on a heap with the blocks of two slabs of the
// class 8.  Then it releases the address of body, and blocks of the two slabs in
// turn, until the bin is full and one release flushes it.  The slabs of the run
// alternate, so the flush takes each block in a step of its own.
template <class BadAddress>
void expect_dies_in_the_steps(TestRunnerCtx const& test, BadAddress const& body, core::TextView text) {
    expect_dies(
        test,
        [&body] noexcept {
            core::Box<Held> held = core::mint_box<Held>(::foundation::effects::testing::test().alloc);
            held = core::with_mut(std::move(held), [&body](Held& blocks) noexcept {
                alloc::HeapState& heap = alloc::claim_thread_heap(grant_alloc());
                take_two_slabs(heap, blocks);
                release_raw(heap, class_of(8), body(heap, blocks));
                for (std::size_t position = 1; position <= alloc::bin_capacity(class_of(8)); ++position) {
                    std::size_t const slab_start = position % 2 * kSlotsOfClassEight;
                    release_raw(heap, class_of(8), blocks.blocks.at(held_at(slab_start + position)));
                }
            });
        },
        text);
}

// The bad releases of the test above, in a run whose slabs alternate.
void bad_releases_die_in_the_steps(TestRunnerCtx const& test) {
    expect_dies_in_the_steps(
        test,
        [](alloc::HeapState& heap, Held const& blocks) noexcept {
            alloc::AddressWord const block = blocks.blocks.at(held_at(0));
            release_raw(heap, class_of(8), block);
            return block;
        },
        "a double free");
    expect_dies_in_the_steps(
        test,
        [](alloc::HeapState& /*heap*/, Held const& blocks) noexcept {
            return alloc::AddressWord{static_cast<std::uint64_t>(blocks.blocks.at(held_at(0))) + 16};
        },
        "which is not the first byte of a slot");
    expect_dies_in_the_steps(
        test, [](alloc::HeapState& heap, Held const& /*blocks*/) noexcept { return allocate_raw(heap, class_of(1)); },
        "and its slab holds the class 1");
    expect_dies_in_the_steps(
        test,
        [](alloc::HeapState& /*heap*/, Held const& /*blocks*/) noexcept {
            return on_other_thread(
                [] noexcept { return allocate_raw(alloc::claim_thread_heap(grant_alloc()), class_of(8)); });
        },
        "and its chunk has the owner");
    expect_dies_in_the_steps(
        test,
        [](alloc::HeapState& /*heap*/, Held const& /*blocks*/) noexcept {
            return alloc::AddressWord{std::uint64_t{4096}};
        },
        "and the address is outside the window");
    pass(test, "  bad_releases_die_in_the_steps: PASSED\n");
}

}  // namespace

int main() {
    TestRunnerCtx const test{::foundation::effects::testing::test()};
    each_class_in_both_orders(test);
    sequence_is_the_same_on_two_heaps(test);
    first_allocation_claims_through_the_sentinel(test);
    flush_takes_each_slab_and_each_word(test);
    census_beside_a_claim_of_chunks(test);
    tagged_block_goes_back_to_its_heap(test);
    bad_releases_die_at_the_flush(test);
    bad_releases_die_in_the_steps(test);
    pass(test, "test_alloc_heap_state: PASSED\n");
    return 0;
}
