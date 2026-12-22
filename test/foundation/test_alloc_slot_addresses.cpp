// The addresses of the blocks of a heap of the allocator of the base
// (foundation/alloc/HeapState.h) under a mixed load.
//
// A block takes its place from its neighbours: the free slots of its slab, and
// the free units of a chunk of large runs that other classes share.  So a case
// with one class, or with one neighbour, shows little.  The test takes and
// releases blocks of each of the 64 classes in a random order, from a fixed
// Philox key.  Phases with more takes and phases with more releases follow each
// other, and the bins go back to the slabs from time to time, so the chunks fill,
// empty and mix.  After each take:
//   - The first byte of the block is a multiple of the alignment of its class,
//     the largest power of two that divides the slot.  Each layout that takes
//     the class has an alignment that divides it (the size classes of
//     foundation/alloc/Layout.h).
//   - The block overlaps no live block.
// At the end, each block goes back, and the census finds no taken slot.
//
// Each sequence prints the most chunks that the heap held.
//
// A second case takes one block of each class below 4 KiB from a heap with no
// block.  Each one starts in a cache line of its page that no smaller class
// got, and none starts a page (the first slot of
// foundation/alloc/HeapState.h).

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
using ::fixy::check::pass;

// The most live blocks, the steps of a sequence, the steps of a phase, and the
// steps between two flushes of the bins.
constexpr std::size_t kMostLive = 1024;
constexpr std::size_t kSteps = 24000;
constexpr std::size_t kPhaseSteps = 1500;
constexpr std::size_t kFlushSteps = 400;
// The keys of the sequences.
constexpr core::FixedArray<std::uint64_t, 3> kKeys{0x534C4F5431ULL, 0x534C4F5432ULL, 0x534C4F5433ULL};

// A base page and a cache line.
constexpr std::uint64_t kPageBytes = 4096;
constexpr std::uint64_t kLineBytes = 64;

using LiveIndex = core::Index<kMostLive>;

[[nodiscard]] LiveIndex live_at(std::size_t raw) noexcept {
    return LiveIndex::check(raw).expect("a live block lies below kMostLive");
}

[[nodiscard]] alloc::SizeClass class_of(std::uint32_t value) noexcept {
    return alloc::SizeClass::check(core::narrow<std::uint8_t>(value).expect("a class of the test fits a byte"))
        .expect("a class of the test lies in 1 to 64");
}

[[nodiscard]] std::uint32_t draw_of(std::size_t index, std::uint64_t key) noexcept {
    core::Philox4x32::Counter const words = core::Philox4x32::generate(std::uint64_t{index / 4}, key);
    return words.at(core::Index<4>::check(index % 4).expect("a word of a block lies below 4"));
}

// The live blocks in the order of their addresses, with their classes.  The
// notes are larger than each slot, so their storage is a span, and no census of
// the heap counts it.
struct Live {
    core::FixedArray<std::uint64_t, kMostLive> firsts{};
    core::FixedArray<std::uint8_t, kMostLive> classes{};
    std::size_t count = 0;
    core::FixedArray<std::uint8_t, alloc::kLargestSlotBytes> more_than_a_slot{};

    [[nodiscard]] std::uint64_t end_of(std::size_t position) const noexcept {
        return firsts.at(live_at(position)) + alloc::slot_bytes(class_of(classes.at(live_at(position)))).raw();
    }

    // Adds a block at its place in the order.  True when it overlaps neither
    // neighbour.  Complexity: O(count).
    [[nodiscard]] bool add(std::uint64_t first, alloc::SizeClass size_class) noexcept {
        std::size_t place = count;
        while (place != 0 && firsts.at(live_at(place - 1)) > first) {
            firsts.set(live_at(place), firsts.at(live_at(place - 1)));
            classes.set(live_at(place), classes.at(live_at(place - 1)));
            --place;
        }
        firsts.set(live_at(place), first);
        classes.set(live_at(place), size_class.number);
        ++count;
        bool const is_after_lower = place == 0 || end_of(place - 1) <= first;
        bool const is_before_upper = place + 1 == count || end_of(place) <= firsts.at(live_at(place + 1));
        return is_after_lower && is_before_upper;
    }

    // Takes the block at the position out.  Complexity: O(count).
    void remove(std::size_t position) noexcept {
        for (std::size_t place = position; place + 1 < count; ++place) {
            firsts.set(live_at(place), firsts.at(live_at(place + 1)));
            classes.set(live_at(place), classes.at(live_at(place + 1)));
        }
        --count;
    }
};

// What a sequence found: the class of the first block at a wrong address, and
// the class of a block that overlaps a live one, which ends the sequence.
struct Found {
    std::size_t takes = 0;
    std::size_t most_chunks = 0;
    std::size_t most_large_chunks = 0;
    std::uint32_t misaligned_class = 0;
    std::uint32_t overlapping_class = 0;
    bool is_empty_at_the_end = false;
};

void release_at(alloc::HeapState& heap, Live& live, std::size_t position) noexcept {
    ::foundation::heap::RawHeap::release(::foundation::effects::testing::test(), heap,
                                         class_of(live.classes.at(live_at(position))),
                                         alloc::AddressWord{live.firsts.at(live_at(position))});
    live.remove(position);
}

[[nodiscard]] Found run_sequence(alloc::HeapState& heap, Live& live, std::uint64_t key) noexcept {
    Found found{};
    for (std::size_t step = 0; step < kSteps; ++step) {
        std::uint32_t const word = draw_of(step, key);
        // Three of four steps take a block in one phase, and one of four in the
        // next one.
        bool const is_filling = (step / kPhaseSteps) % 2 == 0;
        bool const is_take_drawn = (word & 3) == 0 ? !is_filling : is_filling;
        bool const should_take = live.count == 0 || (is_take_drawn && live.count < kMostLive);
        if (should_take) {
            alloc::SizeClass const size_class = class_of(1 + (word >> 8) % alloc::kSizeClassCount);
            auto const first = static_cast<std::uint64_t>(
                ::foundation::heap::RawHeap::allocate(::foundation::effects::testing::test(), heap, size_class));
            ++found.takes;
            std::uint64_t const slot = alloc::slot_bytes(size_class).raw();
            std::uint64_t const alignment = slot & (std::uint64_t{0} - slot);
            if ((first & (alignment - 1)) != 0 && found.misaligned_class == 0) {
                found.misaligned_class = size_class.number;
            }
            if (!live.add(first, size_class)) {
                found.overlapping_class = size_class.number;
                return found;
            }
        } else {
            release_at(heap, live, (word >> 8) % live.count);
        }
        if (step % kFlushSteps == kFlushSteps - 1) {
            heap.flush_bins();
            alloc::HeapCensus const census = heap.census();
            found.most_chunks = core::max(found.most_chunks, census.chunks().raw());
            found.most_large_chunks = core::max(found.most_large_chunks, census.large_chunks().raw());
        }
    }
    while (live.count != 0) {
        release_at(heap, live, live.count - 1);
    }
    heap.flush_bins();
    found.is_empty_at_the_end = heap.census().taken_slots().raw() == 0;
    return found;
}

// The value of body, which runs on a second thread that the call joins.
template <class Body>
[[nodiscard]] auto on_other_thread(Body body) {
    ::fixy::BgLoadCtx const bg{::foundation::effects::testing::bg()};
    auto const values = ::fixy::thread::run_joined(bg, ::fixy::thread::ThreadOptions{}, std::move(body))
                            .expect("the host starts the thread of the test");
    return values.at(::fixy::index<0>());
}

// True for one sequence on the fresh heap of a thread of its own with no wrong
// block.  It prints the counts of the sequence.
[[nodiscard]] bool is_sequence_right(std::uint64_t key) {
    Found const found = on_other_thread([key] noexcept {
        core::Box<Live> live = core::mint_box<Live>(::foundation::effects::testing::test().alloc);
        [[maybe_unused]] auto [result, notes] = core::with_mut(std::move(live), [key](Live& blocks) noexcept {
            return run_sequence(alloc::claim_thread_heap(::foundation::effects::testing::test().alloc), blocks, key);
        });
        return result;
    });
    ::fixy::report(::fixy::Sink::Out, "  key {}: {} takes, at most {} chunks, {} of them of large runs\n", key,
                   found.takes, found.most_chunks, found.most_large_chunks);
    if (found.misaligned_class != 0) {
        ::fixy::report(::fixy::Sink::Err, "  a block of the class {} does not lie at the alignment of its slot\n",
                       found.misaligned_class);
    }
    if (found.overlapping_class != 0) {
        ::fixy::report(::fixy::Sink::Err, "  a block of the class {} overlaps a live block\n", found.overlapping_class);
    }
    bool const is_each_block_right = found.misaligned_class == 0 && found.overlapping_class == 0;
    return is_each_block_right && found.takes > kSteps / 4 && found.most_large_chunks != 0 && found.is_empty_at_the_end;
}

// The class whose first block shares its cache line of a page with the first
// block of a smaller class, or with the start of a page, or 0 for none.  The
// heap holds no block at the start, so each class starts a slab.
[[nodiscard]] std::uint32_t class_with_a_shared_line(alloc::HeapState& heap) noexcept {
    heap.flush_bins();
    if (heap.census().taken_slots().raw() != 0) core::fatal("the heap of the thread holds a block before the test");
    std::uint64_t taken_lines = 1;
    for (std::uint32_t value = 1; alloc::slot_bytes(class_of(value)).raw() < kPageBytes; ++value) {
        auto const first = static_cast<std::uint64_t>(
            ::foundation::heap::RawHeap::allocate(::foundation::effects::testing::test(), heap, class_of(value)));
        ::foundation::heap::RawHeap::release(::foundation::effects::testing::test(), heap, class_of(value),
                                             alloc::AddressWord{first});
        std::uint64_t const line = std::uint64_t{1} << (first % kPageBytes / kLineBytes);
        if ((taken_lines & line) != 0) return value;
        taken_lines |= line;
    }
    return 0;
}

}  // namespace

int main() {
    TestRunnerCtx const test{::foundation::effects::testing::test()};
    std::uint32_t const shared = on_other_thread([] noexcept {
        return class_with_a_shared_line(alloc::claim_thread_heap(::foundation::effects::testing::test().alloc));
    });
    if (shared != 0) {
        ::fixy::report(::fixy::Sink::Err, "  the first block of the class {} shares its line of a page\n", shared);
    }
    CRUCIBLE_TEST_ASSERT(test, shared == 0);
    bool is_each_sequence_right = true;
    for (std::uint64_t const key : kKeys) {
        bool const is_right = is_sequence_right(key);
        is_each_sequence_right = is_each_sequence_right && is_right;
    }
    CRUCIBLE_TEST_ASSERT(test, is_each_sequence_right);
    pass(test, "test_alloc_slot_addresses: PASSED\n");
    return 0;
}
