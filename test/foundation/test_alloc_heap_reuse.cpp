// The heaps of foundation/alloc/Root.h serve more threads than the heap table has
// places.
//
//   - 72 threads hold a heap at the same time, so the root has 73 heaps with the
//     one of the first thread.  Then the heap table reads full, and 1,024 threads
//     of the thread door, 64 at a time, each take a block and free the block of a
//     thread of the batch before.  So most frees reach an orphan heap.  No claim
//     finds a fresh slot, so each of them adopts a heap of an ended thread.
//   - After the last join, 72 threads hold a heap at the same time again.  Each of
//     the 73 heaps then has a thread, so the run lost none.  One heap that the end
//     of a thread does not give back ends the test.
//
// A program with any count of threads does the same steps: it claims a fresh slot
// only while no heap of its node is an orphan.  test_alloc_orphans.cpp and
// test/model/ hold the races of the orphan stacks.

#include <foundation/alloc/HeapState.h>
#include <foundation/alloc/Root.h>
#include <foundation/heap/RawHeap.h>
#include <foundation/heap/RootTesting.h>

#include <fixy/Core.h>
#include <fixy/Ctx.h>
#include <fixy/check/Check.h>
#include <fixy/os/ThreadTasks.h>
#include <fixy/os/Time.h>
#include <foundation/effects/Effect.h>

#include <cstddef>
#include <cstdint>

namespace {

namespace alloc = ::foundation::alloc;
namespace core = ::foundation::core;

using ::fixy::TestRunnerCtx;
using ::fixy::check::pass;
using ::foundation::heap::RootTesting;

// The heap of the calling thread, which claims one at its first call.
[[nodiscard]] alloc::HeapState& own_heap() noexcept {
    return alloc::thread_heap(::foundation::effects::testing::test().alloc);
}

// The class of each block of the test.
constexpr alloc::SizeClass kClass = alloc::SizeClass::constant<4>();

// The raw doors of the engine for the test (foundation/heap/RawHeap.h).
[[nodiscard]] alloc::AddressWord allocate_raw(alloc::HeapState& heap) noexcept {
    return ::foundation::heap::RawHeap::allocate(::foundation::effects::testing::test(), heap, kClass);
}
void release_any_raw(alloc::HeapState& heap, alloc::AddressWord block) noexcept {
    ::foundation::heap::RawHeap::release_any(::foundation::effects::testing::test(), heap, kClass, block);
}

// The threads that start the batches, the threads of a batch, and the batches of
// each starter.  The starters run beside each other, because the start of one
// thread under a sanitizer costs about half a millisecond.
constexpr std::uint32_t kStarters = 8;
constexpr std::uint32_t kBatchThreads = 8;
constexpr std::uint32_t kBatches = 16;

// The block that each thread of the last batch of each starter took.
constexpr std::uint32_t kKeptBlocks = kStarters * kBatchThreads;
using KeptSlot = core::Index<kKeptBlocks>;

// The most threads that hold a heap at one time beside the first thread: each starter and its batch.
constexpr std::size_t kHolders = kStarters + kKeptBlocks;

struct Kept {
    core::FixedArray<alloc::AddressWord, kKeptBlocks> blocks{};
};

// The body of the thread Index of a batch of the starter: it frees the block
// of the thread Index of the batch before, and keeps one block of its own
// heap.
template <std::uint32_t Starter, std::uint32_t Index>
[[nodiscard]] auto batch_body(Kept& kept) noexcept {
    return [&kept] noexcept {
        alloc::HeapState& heap = own_heap();
        KeptSlot const slot{core::StaticIndex<Starter * kBatchThreads + Index>{}};
        release_any_raw(heap, kept.blocks.at(slot));
        kept.blocks.set(slot, allocate_raw(heap));
    };
}

template <std::uint32_t... Indexes>
struct ThreadList {};
template <std::uint32_t Count>
using thread_list_t = ThreadList<__integer_pack(Count)...>;

template <std::uint32_t Starter, std::uint32_t... Indexes>
void run_batch(Kept& kept, ThreadList<Indexes...> /*threads*/) noexcept {
    ::fixy::thread::run_joined_raw_probe(::fixy::BgLoadCtx{::foundation::effects::testing::bg()},
                                         TestRunnerCtx{::foundation::effects::testing::test()},
                                         "the kept blocks are the state of the run", ::fixy::thread::ThreadOptions{},
                                         batch_body<Starter, Indexes>(kept)...)
        .expect("the thread door starts the threads of a batch");
}

// The body of a starter: it runs its batches one after the other.
template <std::uint32_t Starter>
[[nodiscard]] auto starter_body(Kept& kept) noexcept {
    return [&kept] noexcept {
        for (std::uint32_t round = 0; round < kBatches; ++round) {
            run_batch<Starter>(kept, thread_list_t<kBatchThreads>{});
        }
    };
}

template <std::uint32_t... Starters>
void run_starters(Kept& kept, ThreadList<Starters...> /*starters*/) noexcept {
    ::fixy::thread::run_joined_raw_probe(
        ::fixy::BgLoadCtx{::foundation::effects::testing::bg()}, TestRunnerCtx{::foundation::effects::testing::test()},
        "the kept blocks are the state of the run", ::fixy::thread::ThreadOptions{}, starter_body<Starters>(kept)...)
        .expect("the thread door starts the starters");
}

// A sleep of 50 us.
void doze() noexcept {
    constexpr std::uint64_t kNanoseconds = 50000;
    ::fixy::BgLoadCtx const bg{::foundation::effects::testing::bg()};
    static_cast<void>(::fixy::time::mint_bounded_sleep<kNanoseconds>(bg).sleep_for(kNanoseconds));
}

// Runs kHolders threads that each claim a heap, and that end when all of them have one.
void hold_heaps_at_one_time() noexcept {
    core::Atomic<std::size_t> holders{0};
    ::fixy::thread::run_beside_each(
        ::fixy::BgLoadCtx{::foundation::effects::testing::bg()}, ::fixy::thread::ThreadOptions{},
        ::fixy::thread::BesideCount<kHolders>::check(kHolders).expect("the bound is the count"),
        [&holders](::fixy::thread::BesideIndex /*thread*/) noexcept {
            static_cast<void>(own_heap());
            static_cast<void>(holders.fetch_add_acq_rel(1));
            while (holders.load_acquire() != kHolders)
                doze();
        },
        []() noexcept {})
        .expect("the thread door starts the holders");
}

void threads_reuse_the_heaps_of_ended_threads(TestRunnerCtx const& test) {
    alloc::HeapState& own = own_heap();
    Kept kept{};
    for (KeptSlot const slot : core::IndexRange<kKeptBlocks>{}) {
        kept.blocks.set(slot, allocate_raw(own));
    }
    std::uint32_t const live_before = alloc::alloc_root_.live_heaps();
    hold_heaps_at_one_time();
    // No holder can adopt a heap of another one, so each claimed a fresh slot.
    CRUCIBLE_TEST_ASSERT(test, alloc::alloc_root_.claimed_heaps() == 1 + kHolders);
    std::uint32_t const claimed = RootTesting::fill_heap_table(test.cap());
    run_starters(kept, thread_list_t<kStarters>{});
    hold_heaps_at_one_time();
    RootTesting::restore_heap_table(test.cap(), claimed);
    for (KeptSlot const slot : core::IndexRange<kKeptBlocks>{}) {
        release_any_raw(own, kept.blocks.at(slot));
    }
    own.flush_outbox();
    CRUCIBLE_TEST_ASSERT(test, alloc::alloc_root_.live_heaps() == live_before);
    pass(test, "  threads_reuse_the_heaps_of_ended_threads: PASSED\n");
}

}  // namespace

int main() {
    TestRunnerCtx const test{::foundation::effects::testing::test()};
    threads_reuse_the_heaps_of_ended_threads(test);
    pass(test, "test_alloc_heap_reuse: PASSED\n");
    return 0;
}
