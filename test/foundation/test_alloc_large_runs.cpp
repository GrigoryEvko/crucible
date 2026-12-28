// The large runs of foundation/alloc/HeapState.h through its engine doors:
// the classes 53 to 64, each block a run of whole units of 64 KiB in a chunk
// of large runs.
//
//   - On a fresh heap, the runs of each large class fill one chunk lowest
//     first: run k starts at the unit k times the units of the class, and the
//     run that does not fit takes a second chunk.  A run of the class 64 is a
//     whole chunk.  The census after each step agrees with the blocks.
//   - A run that a flush gives back is the next run that a refill of its
//     class takes, so the blocks pack toward the low units.
//   - A refill takes its run from the lowest chunk that holds one, also when the
//     longest free run of a higher chunk is shorter and still holds it.
//   - A run behind a run of another class starts at a whole count of its
//     step, so the block lies at the alignment of its class.  A hole that
//     holds the units and no such start gives no block of the class.
//   - A Philox order of allocations and releases over the classes 53 to 64
//     on the fresh heaps of two threads gives the same class, the same
//     ordinal of the chunk in the heap, and the same offset in the chunk for
//     each block, and a flush at its end leaves no live run.
//   - In a child process: a second release of one run dies, a release of an
//     address inside a run dies, a release with the class of another run
//     dies, a release of a run of another heap dies, and a release of an
//     address outside the window dies.

#include <foundation/alloc/ChunkMap.h>
#include <foundation/alloc/HeapState.h>
#include <foundation/alloc/Layout.h>
#include <foundation/alloc/Root.h>
#include <foundation/heap/RawHeap.h>

#include <fixy/Core.h>
#include <fixy/Ctx.h>
#include <fixy/check/Check.h>
#include <fixy/os/ThreadTasks.h>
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

// The blocks that a test holds at one time, the steps of the Philox
// sequence, and its key.
constexpr std::size_t kMostHeld = 64;
constexpr std::size_t kSteps = 4000;
constexpr std::uint64_t kSequenceKey = 0x4C41524745ULL;
// The chunks of a heap that the ordinals of a trace count.
constexpr std::size_t kMostChunks = 128;

constexpr std::uint32_t kFirstLargeClass = alloc::kLastMediumClass + 1;
constexpr std::uint64_t kUnitBytes = std::uint64_t{1} << alloc::kUnitShift;

using HeldIndex = core::Index<kMostHeld>;
using ChunkOrdinal = core::Index<kMostChunks>;

// The class of a value of 1 to 64.
[[nodiscard]] alloc::SizeClass class_of(std::uint32_t value) noexcept {
    return alloc::SizeClass::check(core::narrow<std::uint8_t>(value).expect("a class of the test fits a byte"))
        .expect("a class of the test lies in 1 to 64");
}

[[nodiscard]] std::uint32_t draw_of(std::size_t index) noexcept {
    core::Philox4x32::Counter const words = core::Philox4x32::generate(std::uint64_t{index / 4}, kSequenceKey);
    return words.at(core::Index<4>::check(index % 4).expect("a word of a block lies below 4"));
}

// The offset of a block from the base of the host window.
[[nodiscard]] std::uint64_t offset_of(alloc::AddressWord block) noexcept {
    auto const base = static_cast<std::uint64_t>(alloc::alloc_root_.window(alloc::kHostWindow).base());
    return static_cast<std::uint64_t>(block) - base;
}

[[nodiscard]] std::uint64_t chunk_of(alloc::AddressWord block) noexcept {
    return offset_of(block) >> alloc::kChunkShift;
}

[[nodiscard]] std::uint64_t unit_of(alloc::AddressWord block) noexcept {
    return (offset_of(block) >> alloc::kUnitShift) & (alloc::kUnitsPerChunk - 1);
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

// True when the census agrees with the blocks of the test and of the bins:
// each taken slot is a live run, the runs and the unit map of each chunk of
// large runs agree, each chunk with a free unit is in a slab heap of the large
// runs, and the heap names each such slab heap with a chunk.
[[nodiscard]] bool is_census_sound(alloc::HeapState const& heap, core::ElementCount held) noexcept {
    alloc::HeapCensus const census = heap.census();
    std::size_t const taken = held.raw() + census.binned_blocks().raw();
    return census.taken_slots().raw() == taken && census.large_runs().raw() == taken
        && census.large_chunks_with_wrong_map().raw() == 0 && census.wrong_chunk_counts().raw() == 0
        && census.large_heap_chunks().raw() == census.large_chunks_with_free_units().raw();
}

// True when a flush of the bins leaves no live run, and each chunk of large
// runs with each unit free.
[[nodiscard]] bool is_empty_after_flush(alloc::HeapState& heap) noexcept {
    heap.flush_bins();
    alloc::HeapCensus const census = heap.census();
    return census.taken_slots().raw() == 0 && census.large_runs().raw() == 0 && census.binned_blocks().raw() == 0
        && census.chunks_with_taken_slots().raw() == 0 && census.large_chunks_with_wrong_map().raw() == 0
        && census.large_chunks().raw() != 0 && census.large_heap_chunks().raw() == census.large_chunks().raw();
}

// The value of body, which runs on a second thread that the call joins.
template <class Body>
[[nodiscard]] auto on_other_thread(Body body) {
    ::fixy::BgLoadCtx const bg{::foundation::effects::testing::bg()};
    auto const values = ::fixy::thread::run_joined(bg, ::fixy::thread::ThreadOptions{}, std::move(body))
                            .expect("the host starts the thread of the test");
    return values.at(::fixy::index<0>());
}

// The runs of each large class on a fresh heap: the runs that fit one chunk
// lie in one chunk from its unit 0 up, and one more run takes a second chunk.
[[nodiscard]] bool fill_each_class(alloc::HeapState& heap, Held& held) noexcept {
    bool is_sound = true;
    for (std::uint32_t value = kFirstLargeClass; value <= alloc::kSizeClassCount; ++value) {
        alloc::SizeClass const size_class = class_of(value);
        std::uint32_t const units = alloc::large_run_units(size_class);
        std::size_t const fitting = alloc::kUnitsPerChunk / units;
        for (std::size_t step = 0; step <= fitting; ++step) {
            alloc::AddressWord const block = allocate_raw(heap, size_class);
            held.blocks.set(held_at(step), block);
            is_sound = is_sound && is_census_sound(heap, core::ElementCount{step + 1});
        }
        std::uint64_t const first_chunk = chunk_of(held.blocks.at(held_at(0)));
        for (std::size_t step = 0; step < fitting; ++step) {
            alloc::AddressWord const block = held.blocks.at(held_at(step));
            is_sound = is_sound && chunk_of(block) == first_chunk && unit_of(block) == step * units;
        }
        alloc::AddressWord const extra = held.blocks.at(held_at(fitting));
        is_sound = is_sound && chunk_of(extra) != first_chunk && unit_of(extra) == 0;
        for (std::size_t step = 0; step <= fitting; ++step) {
            release_raw(heap, size_class, held.blocks.at(held_at(fitting - step)));
            is_sound = is_sound && is_census_sound(heap, core::ElementCount{fitting - step});
        }
        is_sound = is_sound && is_empty_after_flush(heap);
    }
    return is_sound;
}

void each_class_fills_its_chunk(TestRunnerCtx const& test) {
    bool const is_sound = on_other_thread([] noexcept {
        core::Box<Held> held = core::mint_box<Held>(::foundation::effects::testing::test().alloc);
        [[maybe_unused]] auto [sound_run, scratch] = core::with_mut(std::move(held), [](Held& blocks) noexcept {
            return fill_each_class(alloc::claim_thread_heap(grant_alloc()), blocks);
        });
        return sound_run;
    });
    CRUCIBLE_TEST_ASSERT(test, is_sound);
    pass(test, "  each_class_fills_its_chunk: PASSED\n");
}

// Six runs of the class 53 fill 30 units of a chunk.  The flush of the run
// at the unit 10 makes it the lowest free run of 5 units, so the next refill
// takes it.  The flush of the runs at the units 0 and 20 leaves no run of 8
// free units, so a run of the class 56 takes a second chunk, and the next run
// of the class 53 takes the unit 0.
void freed_run_is_taken_first(TestRunnerCtx const& test) {
    bool const is_sound = on_other_thread([] noexcept {
        core::Box<Held> held = core::mint_box<Held>(::foundation::effects::testing::test().alloc);
        [[maybe_unused]] auto [sound_run, scratch] = core::with_mut(std::move(held), [](Held& blocks) noexcept {
            alloc::HeapState& heap = alloc::claim_thread_heap(grant_alloc());
            alloc::SizeClass const small_run = class_of(53);
            for (std::size_t step = 0; step < 6; ++step) {
                blocks.blocks.set(held_at(step), allocate_raw(heap, small_run));
            }
            std::uint64_t const chunk = chunk_of(blocks.blocks.at(held_at(0)));
            release_raw(heap, small_run, blocks.blocks.at(held_at(2)));
            heap.flush_bins();
            alloc::AddressWord const again = allocate_raw(heap, small_run);
            bool sound = again == blocks.blocks.at(held_at(2)) && is_census_sound(heap, core::ElementCount{6});
            release_raw(heap, small_run, blocks.blocks.at(held_at(0)));
            release_raw(heap, small_run, blocks.blocks.at(held_at(4)));
            heap.flush_bins();
            alloc::AddressWord const wide = allocate_raw(heap, class_of(56));
            alloc::AddressWord const low = allocate_raw(heap, small_run);
            sound = sound && chunk_of(wide) != chunk && unit_of(wide) == 0;
            sound = sound && chunk_of(low) == chunk && unit_of(low) == 0;
            sound = sound && is_census_sound(heap, core::ElementCount{6});
            release_raw(heap, small_run, low);
            release_raw(heap, class_of(56), wide);
            release_raw(heap, small_run, blocks.blocks.at(held_at(1)));
            release_raw(heap, small_run, blocks.blocks.at(held_at(3)));
            release_raw(heap, small_run, blocks.blocks.at(held_at(5)));
            release_raw(heap, small_run, again);
            return sound && is_empty_after_flush(heap);
        });
        return sound_run;
    });
    CRUCIBLE_TEST_ASSERT(test, is_sound);
    pass(test, "  freed_run_is_taken_first: PASSED\n");
}

// Eight runs of the class 56, 8 units each, fill two chunks.  A flush then leaves 16 free units in a row in
// the lower chunk and 8 in the higher one.  The next run of the class takes the lower chunk, although the free
// run of the higher one has just its length.
void lowest_chunk_with_a_longer_run_comes_first(TestRunnerCtx const& test) {
    bool const is_sound = on_other_thread([] noexcept {
        core::Box<Held> held = core::mint_box<Held>(::foundation::effects::testing::test().alloc);
        [[maybe_unused]] auto [sound_run, scratch] = core::with_mut(std::move(held), [](Held& blocks) noexcept {
            alloc::HeapState& heap = alloc::claim_thread_heap(grant_alloc());
            alloc::SizeClass const eight_units = class_of(56);
            constexpr std::size_t kInChunk = 4;
            for (std::size_t step = 0; step < 2 * kInChunk; ++step)
                blocks.blocks.set(held_at(step), allocate_raw(heap, eight_units));
            std::uint64_t const lower = chunk_of(blocks.blocks.at(held_at(0)));
            std::uint64_t const higher = chunk_of(blocks.blocks.at(held_at(kInChunk)));
            bool sound = lower < higher;
            for (std::size_t const step : core::FixedArray<std::size_t, 3>{0, 1, kInChunk})
                release_raw(heap, eight_units, blocks.blocks.at(held_at(step)));
            heap.flush_bins();
            alloc::AddressWord const next = allocate_raw(heap, eight_units);
            sound = sound && chunk_of(next) == lower && unit_of(next) == 0;
            sound = sound && is_census_sound(heap, core::ElementCount{2 * kInChunk - 2});
            release_raw(heap, eight_units, next);
            for (std::size_t const step : core::FixedArray<std::size_t, 5>{2, 3, 5, 6, 7})
                release_raw(heap, eight_units, blocks.blocks.at(held_at(step)));
            return sound && is_empty_after_flush(heap);
        });
        return sound_run;
    });
    CRUCIBLE_TEST_ASSERT(test, is_sound);
    pass(test, "  lowest_chunk_with_a_longer_run_comes_first: PASSED\n");
}

// True when the first byte of the block lies at the largest power of two that
// divides the slot of its class.
[[nodiscard]] bool is_block_aligned(alloc::SizeClass size_class, alloc::AddressWord block) noexcept {
    std::uint64_t const slot = alloc::slot_bytes(size_class).raw();
    std::uint64_t const alignment = slot & (std::uint64_t{0} - slot);
    return (static_cast<std::uint64_t>(block) & (alignment - 1)) == 0;
}

// A run of the class 62, 24 units, starts behind a run of 5 units at the unit
// 8, the first whole count of its step.  Then six runs of 5 units fill 30
// units of the next chunk, and the flush of the runs at the units 5 and 10
// leaves ten free units from the unit 5.  These hold 8 units, and no run of 8
// units at the unit 8, so a run of the class 56 takes another chunk.  Seven
// units have the step 1, so a run of the class 55 takes the unit 5.
void each_run_starts_at_its_step(TestRunnerCtx const& test) {
    bool const is_sound = on_other_thread([] noexcept {
        core::Box<Held> held = core::mint_box<Held>(::foundation::effects::testing::test().alloc);
        [[maybe_unused]] auto [sound_run, scratch] = core::with_mut(std::move(held), [](Held& blocks) noexcept {
            alloc::HeapState& heap = alloc::claim_thread_heap(grant_alloc());
            alloc::SizeClass const five_units = class_of(53);
            alloc::AddressWord const first = allocate_raw(heap, five_units);
            alloc::AddressWord const wide = allocate_raw(heap, class_of(62));
            bool sound = unit_of(first) == 0 && chunk_of(wide) == chunk_of(first) && unit_of(wide) == 8;
            sound = sound && is_block_aligned(class_of(62), wide) && is_census_sound(heap, core::ElementCount{2});
            // The two runs leave three free units, so the next runs of 5 units
            // start in a chunk of their own.
            alloc::AddressWord const rest = allocate_raw(heap, five_units);
            sound = sound && chunk_of(rest) != chunk_of(first) && unit_of(rest) == 0;
            blocks.blocks.set(held_at(0), rest);
            for (std::size_t step = 1; step < 6; ++step) {
                blocks.blocks.set(held_at(step), allocate_raw(heap, five_units));
                sound = sound && unit_of(blocks.blocks.at(held_at(step))) == 5 * step;
            }
            release_raw(heap, five_units, blocks.blocks.at(held_at(1)));
            release_raw(heap, five_units, blocks.blocks.at(held_at(2)));
            heap.flush_bins();
            alloc::AddressWord const eight = allocate_raw(heap, class_of(56));
            alloc::AddressWord const seven = allocate_raw(heap, class_of(55));
            sound = sound && chunk_of(eight) != chunk_of(rest) && is_block_aligned(class_of(56), eight);
            sound = sound && chunk_of(seven) == chunk_of(rest) && unit_of(seven) == 5;
            sound = sound && is_census_sound(heap, core::ElementCount{8});
            release_raw(heap, class_of(55), seven);
            release_raw(heap, class_of(56), eight);
            for (std::size_t step = 3; step < 6; ++step) {
                release_raw(heap, five_units, blocks.blocks.at(held_at(step)));
            }
            release_raw(heap, five_units, rest);
            release_raw(heap, class_of(62), wide);
            release_raw(heap, five_units, first);
            return sound && is_empty_after_flush(heap);
        });
        return sound_run;
    });
    CRUCIBLE_TEST_ASSERT(test, is_sound);
    pass(test, "  each_run_starts_at_its_step: PASSED\n");
}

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
    core::FixedArray<std::uint64_t, kMostChunks> chunks{};
    std::size_t count = 0;

    [[nodiscard]] std::size_t ordinal_of(std::uint64_t chunk) noexcept {
        for (std::size_t raw = 0; raw < count; ++raw) {
            if (chunks.at(ChunkOrdinal::check(raw).expect("an ordinal below the count")) == chunk) return raw;
        }
        chunks.set(ChunkOrdinal::check(count).expect("a heap of the test takes at most kMostChunks chunks"), chunk);
        return count++;
    }
};

// A Philox order of allocations and releases over the classes 53 to 64, with
// the census after each step, and the release of each block at the end.
[[nodiscard]] Trace run_sequence(alloc::HeapState& heap, Held& held) noexcept {
    Trace trace{};
    Ordinals ordinals{};
    std::uint32_t const large_classes = alloc::kSizeClassCount - alloc::kLastMediumClass;
    for (std::size_t step = 0; step < kSteps; ++step) {
        std::uint32_t const word = draw_of(step);
        bool const should_allocate = held.count == 0 || ((word & 1) != 0 && held.count < kMostHeld);
        if (should_allocate) {
            std::uint32_t const value = kFirstLargeClass + ((word >> 8) % large_classes);
            alloc::SizeClass const size_class = class_of(value);
            alloc::AddressWord const block = allocate_raw(heap, size_class);
            trace.is_sound = trace.is_sound && is_block_aligned(size_class, block);
            held.blocks.set(held_at(held.count), block);
            held.classes.set(held_at(held.count), size_class.number);
            ++held.count;
            trace.hash.add(value);
            trace.hash.add(ordinals.ordinal_of(chunk_of(block)));
            trace.hash.add(offset_of(block) & (alloc::kChunkBytes - 1));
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
    trace.is_sound = trace.is_sound && is_empty_after_flush(heap);
    return trace;
}

void sequence_is_the_same_on_two_heaps(TestRunnerCtx const& test) {
    auto const run_on_fresh_heap = [] noexcept {
        core::Box<Held> held = core::mint_box<Held>(::foundation::effects::testing::test().alloc);
        [[maybe_unused]] auto [trace, scratch] = core::with_mut(std::move(held), [](Held& blocks) noexcept {
            return run_sequence(alloc::claim_thread_heap(grant_alloc()), blocks);
        });
        return trace;
    };
    Trace const first = on_other_thread(run_on_fresh_heap);
    Trace const second = on_other_thread(run_on_fresh_heap);
    CRUCIBLE_TEST_ASSERT(test, first.is_sound && second.is_sound);
    CRUCIBLE_TEST_ASSERT(test, first.allocations > kSteps / 4 && first.allocations == second.allocations);
    CRUCIBLE_TEST_ASSERT(test, first.hash.value == second.hash.value);
    pass(test, "  sequence_is_the_same_on_two_heaps: PASSED\n");
}

// Takes one run of the class 53 and one of the class 56 into HELD, and gives
// the blocks of the bins back, so each bin is empty.
void take_two_runs(alloc::HeapState& heap, Held& held) noexcept {
    held.blocks.set(held_at(0), allocate_raw(heap, class_of(53)));
    held.blocks.set(held_at(1), allocate_raw(heap, class_of(56)));
    heap.flush_bins();
}

void bad_releases_die_at_the_flush(TestRunnerCtx const& test) {
    // A second release of one run: the flush of the first release frees the
    // run, and the second release finds its first unit free.
    expect_dies(
        test,
        [] noexcept {
            core::Box<Held> held = core::mint_box<Held>(::foundation::effects::testing::test().alloc);
            held = core::with_mut(std::move(held), [](Held& blocks) noexcept {
                alloc::HeapState& heap = alloc::claim_thread_heap(grant_alloc());
                take_two_runs(heap, blocks);
                release_raw(heap, class_of(53), blocks.blocks.at(held_at(0)));
                heap.flush_bins();
                release_raw(heap, class_of(53), blocks.blocks.at(held_at(0)));
                heap.flush_bins();
            });
        },
        "a double free");
    // A release of the second unit of a live run of the class 56.
    expect_dies(
        test,
        [] noexcept {
            core::Box<Held> held = core::mint_box<Held>(::foundation::effects::testing::test().alloc);
            held = core::with_mut(std::move(held), [](Held& blocks) noexcept {
                alloc::HeapState& heap = alloc::claim_thread_heap(grant_alloc());
                take_two_runs(heap, blocks);
                auto const inside = static_cast<std::uint64_t>(blocks.blocks.at(held_at(1))) + kUnitBytes;
                release_raw(heap, class_of(56), alloc::AddressWord{inside});
                heap.flush_bins();
            });
        },
        "and its slab holds the class 0");
    // A release of an address 4 KiB inside the first unit of a run.
    expect_dies(
        test,
        [] noexcept {
            core::Box<Held> held = core::mint_box<Held>(::foundation::effects::testing::test().alloc);
            held = core::with_mut(std::move(held), [](Held& blocks) noexcept {
                alloc::HeapState& heap = alloc::claim_thread_heap(grant_alloc());
                take_two_runs(heap, blocks);
                auto const inside = static_cast<std::uint64_t>(blocks.blocks.at(held_at(0))) + 4096;
                release_raw(heap, class_of(53), alloc::AddressWord{inside});
                heap.flush_bins();
            });
        },
        "which is not the first byte of a slot");
    // A release of a run of the class 53 with the class 56.
    expect_dies(
        test,
        [] noexcept {
            core::Box<Held> held = core::mint_box<Held>(::foundation::effects::testing::test().alloc);
            held = core::with_mut(std::move(held), [](Held& blocks) noexcept {
                alloc::HeapState& heap = alloc::claim_thread_heap(grant_alloc());
                take_two_runs(heap, blocks);
                release_raw(heap, class_of(56), blocks.blocks.at(held_at(0)));
                heap.flush_bins();
            });
        },
        "and its slab holds the class 53");
    // A release of a run of the heap of a second thread.
    expect_dies(
        test,
        [] noexcept {
            core::Box<Held> held = core::mint_box<Held>(::foundation::effects::testing::test().alloc);
            held = core::with_mut(std::move(held), [](Held& blocks) noexcept {
                alloc::HeapState& heap = alloc::claim_thread_heap(grant_alloc());
                take_two_runs(heap, blocks);
                alloc::AddressWord const foreign = on_other_thread(
                    [] noexcept { return allocate_raw(alloc::claim_thread_heap(grant_alloc()), class_of(53)); });
                release_raw(heap, class_of(53), foreign);
                heap.flush_bins();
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
                take_two_runs(heap, blocks);
                release_raw(heap, class_of(53), alloc::AddressWord{std::uint64_t{4096}});
                heap.flush_bins();
            });
        },
        "and the address is outside the window");
    pass(test, "  bad_releases_die_at_the_flush: PASSED\n");
}

}  // namespace

int main() {
    TestRunnerCtx const test{::foundation::effects::testing::test()};
    each_class_fills_its_chunk(test);
    freed_run_is_taken_first(test);
    lowest_chunk_with_a_longer_run_comes_first(test);
    each_run_starts_at_its_step(test);
    sequence_is_the_same_on_two_heaps(test);
    bad_releases_die_at_the_flush(test);
    pass(test, "test_alloc_large_runs: PASSED\n");
    return 0;
}
