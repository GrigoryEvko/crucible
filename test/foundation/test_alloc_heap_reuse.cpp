// The heaps of foundation/alloc/Root.h serve more threads than the heap table has
// places.
//
//   - 100,032 threads of the thread door, 64 at a time, each take a block and
//     free the block of a thread of the batch before, so most frees reach an
//     orphan heap.  The table has 65,534 places, so a heap that each thread
//     keeps fills it.  The ThreadSanitizer build runs 1,024 of them.  The heap
//     table takes at most 73 fresh slots for each node, and after the last
//     join the count of the held heaps is the count before the run.
//
// This program runs with detect_stack_use_after_return=0
// (test/foundation/CMakeLists.txt).  With that option on, AddressSanitizer
// gives each thread a second stack, the fake stack.  Its map and its unmap at
// each thread take more than half of the time of this program.  So this program
// does not find a use of a stack object after the return of its function.  It
// still finds each other defect that AddressSanitizer looks for.  The threads of
// test_alloc_heap_life.cpp start through the same door, and claim and detach
// their heaps through the same functions, with the option on.

#include <foundation/alloc/HeapState.h>
#include <foundation/alloc/Root.h>
#include <foundation/heap/RawHeap.h>

#include <fixy/Core.h>
#include <fixy/Ctx.h>
#include <fixy/check/Check.h>
#include <fixy/os/ThreadTasks.h>
#include <foundation/effects/Effect.h>

#include <cstddef>
#include <cstdint>

namespace {

namespace alloc = ::foundation::alloc;
namespace core = ::foundation::core;

using ::fixy::TestRunnerCtx;
using ::fixy::check::pass;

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

// The threads that start the batches, the threads of a batch, the batches
// of each starter, and the threads of the run.  The starters run beside each
// other, because the start of one thread under a sanitizer costs about half
// a millisecond.
constexpr std::uint32_t kStarters = 8;
constexpr std::uint32_t kBatchThreads = 8;
// Under ThreadSanitizer, each thread start costs about 90 million
// instructions, so 100,032 threads cost more than four times the instruction
// limit of a test (the rule step-cost).  So that build runs 16 batches of
// each starter, 1,024 threads: it checks the races of the claim, the detach
// and the adoption at 64 threads, and each other build checks the count of
// threads past the size of the heap table.
#if defined(__SANITIZE_THREAD__)
constexpr std::uint32_t kBatches = 16;
#else
constexpr std::uint32_t kBatches = 1563;
static_assert(std::size_t{kStarters} * kBatchThreads * kBatches >= 100000);
static_assert(std::size_t{kStarters} * kBatchThreads * kBatches > alloc::kHeapCount);
#endif

// The block that each thread of the last batch of each starter took.
constexpr std::uint32_t kKeptBlocks = kStarters * kBatchThreads;
using KeptSlot = core::Index<kKeptBlocks>;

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

// The stack of a thread of a batch.  A sanitizer clears the shadow of the
// whole stack at the end of each thread, so a small stack keeps the run of
// 100,032 threads short.
constexpr std::size_t kBatchStackBytes = std::size_t{256} << 10;

template <std::uint32_t Starter, std::uint32_t... Indexes>
void run_batch(Kept& kept, ThreadList<Indexes...> /*threads*/) noexcept {
    ::fixy::thread::run_joined_raw_probe(
        ::fixy::BgLoadCtx{::foundation::effects::testing::bg()}, TestRunnerCtx{::foundation::effects::testing::test()},
        "the kept blocks are the state of the run", ::fixy::thread::ThreadOptions{.stack_bytes = kBatchStackBytes},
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

void threads_reuse_the_heaps_of_ended_threads(TestRunnerCtx const& test) {
    alloc::HeapState& own = own_heap();
    Kept kept{};
    for (KeptSlot const slot : core::IndexRange<kKeptBlocks>{}) {
        kept.blocks.set(slot, allocate_raw(own));
    }
    std::uint32_t const claimed_before = alloc::alloc_root_.claimed_heaps();
    std::uint32_t const live_before = alloc::alloc_root_.live_heaps();
    run_starters(kept, thread_list_t<kStarters>{});
    for (KeptSlot const slot : core::IndexRange<kKeptBlocks>{}) {
        release_any_raw(own, kept.blocks.at(slot));
    }
    own.flush_outbox();
    // At most this thread, the starters and the threads of the batches hold
    // a heap at one time.  A claim takes a fresh slot only when no heap of
    // its node is an orphan, so each node has at most that many heaps.
    std::uint32_t const fresh = alloc::alloc_root_.claimed_heaps() - claimed_before;
    CRUCIBLE_TEST_ASSERT(test, alloc::alloc_root_.live_heaps() == live_before);
    CRUCIBLE_TEST_ASSERT(test, fresh <= (1 + kStarters + kKeptBlocks) * alloc::kHeapNodeCount);
    pass(test, "  threads_reuse_the_heaps_of_ended_threads: PASSED\n");
}

}  // namespace

int main() {
    TestRunnerCtx const test{::foundation::effects::testing::test()};
    threads_reuse_the_heaps_of_ended_threads(test);
    pass(test, "test_alloc_heap_reuse: PASSED\n");
    return 0;
}
