// The blocks that go back by their address alone (the blocks of an address of foundation/alloc/AmbientBlock.h).
//
//   - The blocks of each class go back in a drawn order.  Then the heap holds no taken slot, and each bitmap is right.
//     The blocks of one class fill more than one unit, so the class of a block comes from the record of its own unit.
//   - A mixed stream of blocks of up to 40 MiB: each block keeps its first and its last word until its release.
//   - The unit 0 of a chunk of small slabs changes its class while a later unit holds blocks, and these go back.
//   - A span starts at a whole count of 2 MiB, and its block 64 bytes after that.  Each one goes back to the stack of its own
//     class, so a second round of the same sizes maps nothing.  A block of more than 1 GiB has no stack, and it is unmapped.
//   - Four threads give the blocks of each other back, while each heap takes blocks of changing classes.
//   - A thread with no heap gives a slot and a larger block back.
//   - A refusal of the host gives the address 0.
//   - The heap tells its slots and its spans from the memory of another owner, also when a map of that owner starts where
//     a span does and holds the words that stand in front of a block.
//   - A second release of a block, an address inside of one and an address outside of the allocator end the process.
//   - A thread keeps the last large block that it gave for its next take of the same size.  The next block takes its
//     place, slow paths of the heap give it home, and a second release of it ends the process.
// Each case but the one of the spans runs two times: with the large blocks, and then with none, so the slots and the spans
// serve each size.

#include <foundation/alloc/HeapState.h>
#include <foundation/alloc/LargeBlocks.h>
#include <foundation/alloc/Layout.h>
#include <foundation/alloc/OwnerMap.h>
#include <foundation/alloc/Spans.h>

#include <fixy/Core.h>
#include <fixy/Ctx.h>
#include <fixy/check/Check.h>
#include <fixy/os/ThreadTasks.h>
#include <foundation/Platform.h>
#include <foundation/core/Array.h>
#include <foundation/core/Atomic.h>
#include <foundation/core/List.h>
#include <foundation/core/Quantity.h>
#include <foundation/effects/Effect.h>
#include <foundation/heap/RawHeap.h>
#include <foundation/heap/RootTesting.h>
#include <foundation/os/PageSource.h>

#include "limited_child.h"
#include "philox_stream.h"
#include "this_cpu.h"

#include <cstddef>
#include <cstdint>
#include <utility>

namespace {

namespace alloc = ::foundation::alloc;
namespace core = ::foundation::core;

using ::crucible::test::PhiloxStream;
using ::crucible::test::require_clean_exit;
using ::crucible::test::run_under_limit;
using ::fixy::TestRunnerCtx;
using ::fixy::check::expect_dies;
using ::fixy::check::pass;
using ::foundation::heap::RawHeap;

constexpr std::size_t kMiB = std::size_t{1} << 20;
constexpr std::size_t kGiB = std::size_t{1} << 30;
constexpr std::size_t kUnitBytes = core::kHugePageBytes.raw();
constexpr alloc::AddressWord kNoBlock{0};

[[nodiscard]] std::uint64_t raw(alloc::AddressWord address) noexcept { return static_cast<std::uint64_t>(address); }

// A live block with the words that its owner wrote.
struct Held final {
    alloc::AddressWord first{0};
    std::size_t bytes = 0;
    std::uint64_t word = 0;
};

[[nodiscard]] alloc::AddressWord last_word_of(Held const& block) noexcept {
    return alloc::AddressWord{raw(block.first) + block.bytes - sizeof(std::uint64_t)};
}

// The bytes are a whole count of 64, as the bytes of the layout of such a block are.
[[nodiscard]] Held take(TestRunnerCtx const& test, std::size_t bytes, std::uint64_t word) noexcept {
    Held const block{RawHeap::take_of_address(test.cap(), core::ByteCount{bytes}), bytes, word};
    CRUCIBLE_TEST_ASSERT(test, block.first != kNoBlock && raw(block.first) % 64 == 0);
    RawHeap::write_first_word(test.cap(), block.first, word);
    RawHeap::write_first_word(test.cap(), last_word_of(block), ~word);
    return block;
}
void give(TestRunnerCtx const& test, Held const& block) noexcept {
    CRUCIBLE_TEST_ASSERT(test, RawHeap::read_first_word(test.cap(), last_word_of(block)) == ~block.word);
    CRUCIBLE_TEST_ASSERT(test, block.bytes == 64 || RawHeap::read_first_word(test.cap(), block.first) == block.word);
    RawHeap::release_address(test.cap(), block.first);
}

// Each slot is free, and each bitmap agrees with its count.
[[nodiscard]] bool is_heap_empty() noexcept {
    alloc::HeapState& heap = alloc::current_heap();
    heap.flush_bins();
    alloc::HeapCensus const census = heap.census();
    return census.taken_slots().raw() == 0 && census.binned_blocks().raw() == 0
        && census.slabs_with_wrong_bitmap().raw() == 0;
}

// The spans that an owner has: each take less each give.  No take of the test process meets a refusal, so each unmap there
// is a give too.
[[nodiscard]] std::uint64_t count_live_spans() noexcept {
    alloc::SpanCounts const counts = alloc::process_span_counts();
    return counts.fresh_maps + counts.stack_takes - counts.stack_gives - counts.unmaps;
}

// Some live blocks in no order.
template <std::size_t Most>
class LiveBlocks final {
public:
    [[nodiscard]] std::size_t size() const noexcept { return count_; }
    [[nodiscard]] bool is_full() const noexcept { return count_ == Most; }
    void add(Held const& block) noexcept {
        blocks_.set(core::Index<Most>::check(count_).expect("the caller asked if the list is full"), block);
        ++count_;
    }
    [[nodiscard]] Held remove(std::size_t draw) noexcept {
        core::Index<Most> const at = core::Index<Most>::check(draw % count_).expect("the list holds a block");
        core::Index<Most> const last = core::Index<Most>::check(count_ - 1).expect("the list holds a block");
        Held const taken = blocks_.at(at);
        blocks_.set(at, blocks_.at(last));
        --count_;
        return taken;
    }

private:
    core::FixedArray<Held, Most> blocks_{};
    std::size_t count_ = 0;
};

void each_class_goes_back(TestRunnerCtx const& test) {
    PhiloxStream draws{11};
    for (std::uint32_t number = 1; number <= alloc::kSizeClassCount; ++number) {
        alloc::SizeClass const size_class =
            alloc::SizeClass::check(static_cast<std::uint8_t>(number)).expect("a class");
        std::size_t const bytes = alloc::slot_bytes(size_class).raw();
        // The take of a block of an address asks for a whole count of 64 bytes.
        if (bytes % 64 != 0) continue;
        std::size_t const count = core::min(std::size_t{2} * alloc::slab_slots(size_class) + 3, std::size_t{600});
        LiveBlocks<600> blocks{};
        while (blocks.size() != count)
            blocks.add(take(test, bytes, draws.next_wide()));
        while (blocks.size() != 0)
            give(test, blocks.remove(draws.next_word()));
        CRUCIBLE_TEST_ASSERT(test, is_heap_empty());
    }
    pass(test, "  each_class_goes_back: PASSED\n");
}

// The bytes of a tensor: some 64 bytes, a slot of up to 2 MiB, or a span.
[[nodiscard]] std::size_t draw_bytes(PhiloxStream& draws) noexcept {
    std::uint32_t const kind = draws.next_word() % 16;
    if (kind == 0) return 64 * (32769 + draws.next_word() % 622591);
    if (kind < 4) return 64 * (1 + draws.next_word() % 32768);
    return 64 * (1 + draws.next_word() % 64);
}

void mixed_blocks_keep_their_words(TestRunnerCtx const& test) {
    constexpr std::size_t kSteps = 40000;
    PhiloxStream draws{12};
    LiveBlocks<300> blocks{};
    for (std::size_t step = 0; step < kSteps; ++step) {
        bool const gives = blocks.is_full() || (blocks.size() != 0 && draws.next_word() % 2 == 0);
        if (gives)
            give(test, blocks.remove(draws.next_word()));
        else
            blocks.add(take(test, draw_bytes(draws), draws.next_wide()));
    }
    while (blocks.size() != 0)
        give(test, blocks.remove(draws.next_word()));
    CRUCIBLE_TEST_ASSERT(test, is_heap_empty() && count_live_spans() == 0);
    pass(test, "  mixed_blocks_keep_their_words: PASSED\n");
}

// The first unit of a chunk gets another class, and a medium class cannot stand there while a block of the chunk lives.
void unit_zero_can_change_its_class(TestRunnerCtx const& test) {
    constexpr std::size_t kFirstBytes = 1024;
    constexpr std::size_t kFirstCount = 64;
    LiveBlocks<kFirstCount> first{};
    while (!first.is_full())
        first.add(take(test, kFirstBytes, first.size()));
    LiveBlocks<200> later{};
    while (!later.is_full())
        later.add(take(test, 64 * (1 + later.size() % 12), later.size()));
    while (first.size() != 0)
        give(test, first.remove(0));
    alloc::current_heap().flush_bins();
    // The empty slab of the first blocks serves the next class that starts one.
    LiveBlocks<200> next{};
    while (!next.is_full())
        next.add(take(test, 2048, next.size()));
    while (later.size() != 0)
        give(test, later.remove(later.size() / 2));
    while (next.size() != 0)
        give(test, next.remove(next.size() / 3));
    CRUCIBLE_TEST_ASSERT(test, is_heap_empty());
    pass(test, "  unit_zero_can_change_its_class: PASSED\n");
}

// Takes and gives two blocks of each count of units: one with no room for the bytes in front in those units, and one that
// fills them with these bytes.
void take_and_give_each_span(TestRunnerCtx const& test) noexcept {
    auto const swap_two = [&test](std::size_t units) noexcept {
        Held const longer = take(test, units * kUnitBytes, units);
        Held const whole = take(test, units * kUnitBytes - 64, units);
        CRUCIBLE_TEST_ASSERT(test, raw(longer.first) % kUnitBytes == 64 && raw(whole.first) % kUnitBytes == 64);
        give(test, longer);
        give(test, whole);
    };
    for (std::size_t units = 2; units <= 100; ++units)
        swap_two(units);
    for (std::size_t const units : core::FixedArray<std::size_t, 3>{128, 500, 511})
        swap_two(units);
}

// Each memory node has its own stacks of free spans, and a take looks at the ones of the node of its CPU
// (foundation/alloc/Spans.h).  The host can move a thread to a CPU of another node at each moment, and the second round then
// maps fresh spans.  So the case runs on one CPU.
void span_goes_back_to_its_class(TestRunnerCtx const& test) {
    ::fixy::BgLoadCtx const bg{::foundation::effects::testing::bg()};
    ::fixy::thread::run_joined(bg, options_on_this_cpu(), []() noexcept {
        TestRunnerCtx const own{::foundation::effects::testing::test()};
        take_and_give_each_span(own);
        std::uint64_t const mapped = alloc::process_span_counts().fresh_maps;
        std::uint64_t const unmapped = alloc::process_span_counts().unmaps;
        take_and_give_each_span(own);
        CRUCIBLE_TEST_ASSERT(own, count_live_spans() == 0 && alloc::process_span_counts().fresh_maps == mapped);
        for (int round = 0; round < 3; ++round) {
            Held const block = take(own, kGiB + 64, 5);
            CRUCIBLE_TEST_ASSERT(own, raw(block.first) % kUnitBytes == 64);
            give(own, block);
        }
        CRUCIBLE_TEST_ASSERT(own, count_live_spans() == 0 && alloc::process_span_counts().unmaps == unmapped + 3);
    }).expect("the host starts the thread of the case");
    pass(test, "  span_goes_back_to_its_class: PASSED\n");
}

constexpr std::uint32_t kThreads = 4;
constexpr std::size_t kSwapSlots = 256;

// A slot holds the address of a live block, or zero.  The thread that takes an address out owns the block.
constinit core::FixedArray<core::Atomic<std::uint64_t>, kSwapSlots> shared_slots{};

struct Swapper final {
    std::uint32_t name = 0;

    void operator()() const noexcept {
        TestRunnerCtx const test{::foundation::effects::testing::test()};
        PhiloxStream draws{name + 20};
        for (int step = 0; step < 30000; ++step) {
            std::size_t const bytes = draws.next_word() % 512 == 0 ? 3 * kMiB : 64 * (1 + draws.next_word() % 1024);
            alloc::AddressWord const block = RawHeap::take_of_address(test.cap(), core::ByteCount{bytes});
            CRUCIBLE_TEST_ASSERT(test, block != kNoBlock);
            RawHeap::write_first_word(test.cap(), block, raw(block));
            put_(test, draws.next_word() % kSwapSlots, raw(block));
        }
        for (std::size_t slot = name; slot < kSwapSlots; slot += kThreads)
            put_(test, slot, 0);
    }

private:
    // Puts the word into the slot, and ends the block that the slot held.
    static void put_(TestRunnerCtx const& test, std::size_t slot, std::uint64_t word) noexcept {
        core::Index<kSwapSlots> const at = core::Index<kSwapSlots>::check(slot).expect("the draw lies in the slots");
        std::uint64_t const held = shared_slots.with_element(
            at, [word](core::Atomic<std::uint64_t>& cell) noexcept { return cell.exchange_acq_rel(word); });
        if (held == 0) return;
        CRUCIBLE_TEST_ASSERT(test, RawHeap::read_first_word(test.cap(), alloc::AddressWord{held}) == held);
        RawHeap::release_address(test.cap(), alloc::AddressWord{held});
    }
};

void threads_give_the_blocks_of_each_other(TestRunnerCtx const& test) {
    ::fixy::BgLoadCtx const bg{::foundation::effects::testing::bg()};
    ::fixy::thread::run_joined_raw_probe(bg, test, "four threads swap the blocks of their heaps on purpose",
                                         ::fixy::thread::ThreadOptions{}, Swapper{0}, Swapper{1}, Swapper{2},
                                         Swapper{3})
        .expect("the host starts the threads of the case");
    // The end of one thread can leave a block of a later put of another one.
    for (core::Index<kSwapSlots> const at : core::IndexRange<kSwapSlots>{}) {
        std::uint64_t const held = shared_slots.with_element(
            at, [](core::Atomic<std::uint64_t>& cell) noexcept { return cell.exchange_acq_rel(0); });
        if (held != 0) RawHeap::release_address(test.cap(), alloc::AddressWord{held});
    }
    CRUCIBLE_TEST_ASSERT(test, count_live_spans() == 0);
    pass(test, "  threads_give_the_blocks_of_each_other: PASSED\n");
}

void thread_with_no_heap_gives_back(TestRunnerCtx const& test) {
    Held const slot = take(test, 1024, 1);
    Held const medium = take(test, 100000 / 64 * 64, 2);
    Held const large = take(test, 5 * kMiB, 3);
    ::fixy::BgLoadCtx const bg{::foundation::effects::testing::bg()};
    ::fixy::thread::run_joined(bg, ::fixy::thread::ThreadOptions{}, [slot, medium, large]() noexcept {
        TestRunnerCtx const own{::foundation::effects::testing::test()};
        CRUCIBLE_TEST_ASSERT(own, alloc::is_sentinel(alloc::current_front()));
        give(own, large);
        give(own, slot);
        give(own, medium);
    }).expect("the host starts the thread of the case");
    CRUCIBLE_TEST_ASSERT(test, is_heap_empty() && count_live_spans() == 0);
    pass(test, "  thread_with_no_heap_gives_back: PASSED\n");
}

void refused_take_gives_no_address(TestRunnerCtx const& test) {
    // A block past the large ones starts the span source, whose table the limit would refuse.
    give(test, take(test, kGiB + 64, 5));
    require_clean_exit(
        test, run_under_limit(test, core::ByteCount{64 * kMiB}, [&test]() noexcept {
            // The first one is longer than all free spans of the cases before, which the take unmaps to
            // make room.  The second one has no room for the bytes in front of it.
            for (std::size_t const bytes : core::FixedArray<std::size_t, 2>{64 * kGiB, alloc::kMaxBlockBytes}) {
                CRUCIBLE_TEST_ASSERT(test, RawHeap::take_of_address(test.cap(), core::ByteCount{bytes}) == kNoBlock);
            }
            give(test, take(test, 3 * kMiB, 6));
        }));
    pass(test, "  refused_take_gives_no_address: PASSED\n");
}

void heap_knows_its_own_addresses(TestRunnerCtx const& test) {
    auto const holds = [&test](std::uint64_t address) noexcept {
        return RawHeap::holds_address(test.cap(), alloc::AddressWord{address});
    };
    for (std::size_t const bytes : core::FixedArray<std::size_t, 5>{64, 100 * 1024, 200 * 1024, 5 * kMiB, kGiB + 64}) {
        Held const block = take(test, bytes, 9);
        CRUCIBLE_TEST_ASSERT(test, holds(raw(block.first)));
        give(test, block);
    }
    // A map of another owner that starts where a span does.
    ::foundation::os::Reservation const other =
        ::foundation::os::reserve_read_write(core::ByteCount{4 * kMiB}, ::foundation::os::ReserveAlignment::huge_page)
            .expect("the host maps 4 MiB");
    std::uint64_t const start = other.address_of(other.whole());
    CRUCIBLE_TEST_ASSERT(test, start % kUnitBytes == 0 && !holds(start + 64) && !holds(start));
    // The words that src/foundation/alloc/AddressBlock.cpp writes in front of a block, in the memory of that owner.
    RawHeap::write_first_word(test.cap(), alloc::AddressWord{start}, 4 * kMiB);
    RawHeap::write_first_word(test.cap(), alloc::AddressWord{start + 8}, start ^ 0x6B9F3D1C57A2E84DU);
    CRUCIBLE_TEST_ASSERT(test, !holds(start + 64));
    pass(test, "  heap_knows_its_own_addresses: PASSED\n");
}

void wrong_address_ends_the_process(TestRunnerCtx const& test) {
    Held const large = take(test, 5 * kMiB, 7);
    auto const release = [&test](std::uint64_t address) {
        return [&test, address] noexcept { RawHeap::release_address(test.cap(), alloc::AddressWord{address}); };
    };
    core::TextView const no_block{"names no block of the allocator"};
    expect_dies(
        test,
        [&test, large] noexcept {
            RawHeap::release_address(test.cap(), large.first);
            RawHeap::release_address(test.cap(), large.first);
        },
        no_block);
    expect_dies(test, release(raw(large.first) + kUnitBytes), no_block);
    expect_dies(test, release(raw(large.first) + 64), no_block);
    expect_dies(test, release(64 * kGiB + 4096), no_block);
    give(test, large);
    pass(test, "  wrong_address_ends_the_process: PASSED\n");
}

// The kept block of foundation/alloc/AmbientBlock.h.
void thread_keeps_its_last_block(TestRunnerCtx const& test) {
    auto const count_kept = []() noexcept { return alloc::process_large_blocks.census().kept; };
    auto const count_blocks = []() noexcept { return alloc::process_large_blocks.census().blocks; };
    alloc::current_heap().flush_bins();
    std::uint32_t const others = count_blocks();
    Held const low = take(test, kMiB, 1);
    Held const high = take(test, kMiB, 2);
    give(test, low);
    CRUCIBLE_TEST_ASSERT(test, count_kept() == 1 && count_blocks() == others + 1);
    // The hole behind the two blocks serves another size, and the kept block serves its own size.
    Held const longer = take(test, kMiB + 64, 3);
    Held const again = take(test, kMiB, 4);
    CRUCIBLE_TEST_ASSERT(test, longer.first != low.first && again.first == low.first && count_kept() == 0);
    give(test, again);
    give(test, high);
    CRUCIBLE_TEST_ASSERT(test, count_kept() == 1 && count_blocks() == others + 1);
    expect_dies(
        test,
        [first = high.first]() noexcept {
            TestRunnerCtx const own{::foundation::effects::testing::test()};
            RawHeap::release_address(own.cap(), first);
        },
        "names no block of the allocator");
    // A block of more than 2 MiB goes to its space at once.
    Held const wide = take(test, kUnitBytes + 64, 5);
    give(test, wide);
    CRUCIBLE_TEST_ASSERT(test, count_kept() == 1 && take(test, kMiB, 6).first == high.first);
    RawHeap::release_address(test.cap(), high.first);
    // Each refill of a bin is a slow path, and enough of them give the block home.
    LiveBlocks<4 * alloc::kIdleBinPeriod> slots{};
    while (!slots.is_full())
        slots.add(take(test, alloc::kLargestDoorSlotBytes, slots.size()));
    CRUCIBLE_TEST_ASSERT(test, count_kept() == 0 && count_blocks() == others + 1);
    while (slots.size() != 0)
        give(test, slots.remove(0));
    give(test, longer);
    alloc::current_heap().flush_bins();
    CRUCIBLE_TEST_ASSERT(test, count_kept() == 0 && count_blocks() == others);
    pass(test, "  thread_keeps_its_last_block: PASSED\n");
}

}  // namespace

int main() {
    TestRunnerCtx const test{::foundation::effects::testing::test()};
    auto const run_each_case = [&test] {
        each_class_goes_back(test);
        mixed_blocks_keep_their_words(test);
        unit_zero_can_change_its_class(test);
        threads_give_the_blocks_of_each_other(test);
        thread_with_no_heap_gives_back(test);
        refused_take_gives_no_address(test);
        heap_knows_its_own_addresses(test);
        wrong_address_ends_the_process(test);
    };
    run_each_case();
    thread_keeps_its_last_block(test);
    CRUCIBLE_TEST_ASSERT(test,
                         alloc::process_large_blocks.is_open() && alloc::process_large_blocks.census().blocks == 0);
    ::foundation::heap::RootTesting::close_large_range(test.cap());
    pass(test, "  with no large blocks:\n");
    run_each_case();
    span_goes_back_to_its_class(test);
    pass(test, "test_alloc_address_blocks: PASSED\n");
    return 0;
}
