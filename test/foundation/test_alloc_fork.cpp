// The fork of a process that holds the allocator of the base (the init after
// a fork of foundation/alloc/Root.h).
//
//   - In a child process, the test takes the start of an empty root with no
//     init, as a thread does in the middle of the init.  A child of that
//     child finds the start of another fork epoch, ends with the report, and
//     does not spin.  The test runs first, while the root of the test
//     process is empty.
//   - A fork of the C library runs the child hook of the root: the child
//     holds its own heap alone, and a thread of the child takes a fresh slot,
//     not the orphan of a thread of the parent.
//   - A child that reads a wiped canary, as a fork with no hook leaves it,
//     repairs at its next claim.
//   - A free in a child of a block of a sealed heap drops the block and
//     counts it.
//   - A purger of a child that reads a wiped canary makes no repair.  The next claim
//     repairs, and the heap of its thread takes each block back.
//   - A new thread of a child with no hook repairs first, so it seals the heap of the
//     thread that forked.  That heap takes back each block that comes before its next
//     tick, and it is no sealed orphan when its thread ends before the tick.

#include <foundation/alloc/HeapState.h>
#include <foundation/alloc/Layout.h>
#include <foundation/alloc/Outbox.h>
#include <foundation/alloc/Purge.h>
#include <foundation/alloc/Root.h>
#include <foundation/heap/RawHeap.h>
#include <foundation/heap/RootTesting.h>

#include <fixy/Core.h>
#include <fixy/Ctx.h>
#include <fixy/check/Check.h>
#include <fixy/os/ChunkPurger.h>
#include <fixy/os/OwnedThread.h>
#include <fixy/os/ThreadTasks.h>
#include <foundation/Platform.h>
#include <foundation/core/Array.h>
#include <foundation/core/Atomic.h>
#include <foundation/core/Fatal.h>
#include <foundation/core/Index.h>
#include <foundation/core/Text.h>
#include <foundation/effects/Effect.h>

#include <cstddef>
#include <cstdint>

#include "this_cpu.h"

namespace {

namespace alloc = ::foundation::alloc;

using ::fixy::TestRunnerCtx;
using ::fixy::check::expect_dies;
using ::fixy::check::pass;

// The end of a child whose own child ended with the report of a start of
// another epoch.
constexpr ::foundation::core::TextView kGrandchildReported{"the child of a fork during the init ended with the report"};

// The child takes the start, and its own child reads the root.
void take_the_start_and_fork() noexcept {
    TestRunnerCtx const test{::foundation::effects::testing::test()};
    bool const is_taken = ::foundation::heap::RootTesting::take_start(::foundation::effects::testing::test());
    CRUCIBLE_TEST_ASSERT(test, is_taken);
    expect_dies(test, [] noexcept { alloc::ensure_root(); }, "so the init never ends here");
    ::foundation::core::fatal("the child of a fork during the init ended with the report");
}

void child_of_a_fork_during_the_init_ends(TestRunnerCtx const& test) {
    CRUCIBLE_TEST_ASSERT(test, !alloc::alloc_root_.is_ready());
    expect_dies(test, [] noexcept { take_the_start_and_fork(); }, kGrandchildReported);
    pass(test, "  child_of_a_fork_during_the_init_ends: PASSED\n");
}

// The allocation capability of the test, for each claim of a heap.
[[nodiscard]] ::foundation::core::Alloc grant_alloc() noexcept { return ::foundation::effects::testing::test().alloc; }

// Claims a heap on a thread of the thread door, which ends and leaves the heap
// on the orphan stack of its node.  The options name one CPU for the parent and its
// child, so a claim of the child finds each orphan of the parent that a repair
// forgot.
[[nodiscard]] bool claim_on_an_ended_thread(::fixy::thread::ThreadOptions const& one_cpu) noexcept {
    ::fixy::BgLoadCtx const bg{::foundation::effects::testing::bg()};
    auto const values = ::fixy::thread::run_joined(bg, one_cpu, [] noexcept {
                            return !alloc::is_sentinel(alloc::claim_thread_heap(grant_alloc()));
                        }).expect("the host starts the thread of the test");
    return values.at(::fixy::index<0>());
}

// A fork of the C library runs the child hook of the root at once.  The child
// holds its own heap alone, and a thread of the child takes a fresh slot, not
// the orphan that a thread of the parent left.
void child_hook_repairs_at_the_fork(TestRunnerCtx const& test) {
    ::fixy::thread::ThreadOptions const one_cpu = options_on_this_cpu();
    CRUCIBLE_TEST_ASSERT(test, !alloc::is_sentinel(alloc::claim_thread_heap(grant_alloc())));
    CRUCIBLE_TEST_ASSERT(test, claim_on_an_ended_thread(one_cpu));
    std::uint32_t const taken = alloc::alloc_root_.claimed_heaps();
    CRUCIBLE_TEST_ASSERT(test, alloc::alloc_root_.repairs() == 0);
    expect_dies(
        test,
        [taken, one_cpu] noexcept {
            TestRunnerCtx const child{::foundation::effects::testing::test()};
            CRUCIBLE_TEST_ASSERT(child, alloc::alloc_root_.repairs() == 1 && alloc::alloc_root_.live_heaps() == 1);
            CRUCIBLE_TEST_ASSERT(child, claim_on_an_ended_thread(one_cpu));
            CRUCIBLE_TEST_ASSERT(child, alloc::alloc_root_.claimed_heaps() == taken + 1);
            ::foundation::core::fatal("the child repaired at the fork");
        },
        "the child repaired at the fork");
    pass(test, "  child_hook_repairs_at_the_fork: PASSED\n");
}

// A child that reads a wiped canary, as a fork with no hook leaves it, repairs
// at its next claim.
void wiped_canary_repairs_at_the_next_claim(TestRunnerCtx const& test) {
    ::fixy::thread::ThreadOptions const one_cpu = options_on_this_cpu();
    std::uint32_t const taken = alloc::alloc_root_.claimed_heaps();
    expect_dies(
        test,
        [taken, one_cpu] noexcept {
            TestRunnerCtx const child{::foundation::effects::testing::test()};
            // The orphan of the first thread is there when the canary reads wiped, so
            // the claim of the second one must not get it.
            CRUCIBLE_TEST_ASSERT(child, claim_on_an_ended_thread(one_cpu));
            CRUCIBLE_TEST_ASSERT(child, alloc::alloc_root_.claimed_heaps() == taken + 1);
            ::foundation::heap::RootTesting::wipe_canary(::foundation::effects::testing::test());
            CRUCIBLE_TEST_ASSERT(child, alloc::alloc_root_.repairs() == 1);
            CRUCIBLE_TEST_ASSERT(child, claim_on_an_ended_thread(one_cpu));
            CRUCIBLE_TEST_ASSERT(child,
                                 alloc::alloc_root_.repairs() == 2 && alloc::alloc_root_.claimed_heaps() == taken + 2);
            ::foundation::core::fatal("the child repaired at its claim");
        },
        "the child repaired at its claim");
    pass(test, "  wiped_canary_repairs_at_the_next_claim: PASSED\n");
}

// The class of the block of the test of a sealed heap.
constexpr alloc::SizeClass kClass = alloc::SizeClass::constant<4>();

// Takes one block on a thread of the thread door, which ends, so the block
// stays taken in a heap on the orphan stack of its node.
[[nodiscard]] alloc::AddressWord take_on_an_ended_thread() noexcept {
    ::fixy::BgLoadCtx const bg{::foundation::effects::testing::bg()};
    auto const values =
        ::fixy::thread::run_joined(bg, ::fixy::thread::ThreadOptions{}, [] noexcept {
            return ::foundation::heap::RawHeap::allocate(::foundation::effects::testing::test(),
                                                         alloc::claim_thread_heap(grant_alloc()), kClass);
        }).expect("the host starts the thread of the test");
    return values.at(::fixy::index<0>());
}

// A free in a child of a block of a heap that the repair sealed: the post of
// its envelope drops the block and counts it, and no drain of the sealed
// heap would take it.
void free_into_a_sealed_heap_is_dropped(TestRunnerCtx const& test) {
    alloc::AddressWord const block = take_on_an_ended_thread();
    CRUCIBLE_TEST_ASSERT(test, alloc::alloc_root_.dropped_blocks() == 0);
    expect_dies(
        test,
        [block] noexcept {
            TestRunnerCtx const child{::foundation::effects::testing::test()};
            ::foundation::heap::RawHeap::release_any(::foundation::effects::testing::test(),
                                                     alloc::claim_thread_heap(grant_alloc()), kClass, block);
            static_cast<void>(alloc::flush_thread_outbox(grant_alloc()));
            CRUCIBLE_TEST_ASSERT(child, alloc::alloc_root_.dropped_blocks() == 1);
            ::foundation::core::fatal("the child dropped the free into the sealed heap");
        },
        "the child dropped the free into the sealed heap");
    pass(test, "  free_into_a_sealed_heap_is_dropped: PASSED\n");
}

// A purger of a child with no hook flips before the first slow path of the child.  It makes no
// repair, because a purger with no heap would seal the heap of the thread that forked.  The next
// slow path repairs and keeps its own heap, which then takes each of its blocks back from a different
// thread.
void purger_of_a_child_repairs_nothing(TestRunnerCtx const& test) {
    expect_dies(
        test,
        [] noexcept {
            TestRunnerCtx const child{::foundation::effects::testing::test()};
            constexpr std::size_t kBlocks = 64;
            using BlockIndex = ::foundation::core::Index<kBlocks>;
            alloc::HeapState& own = alloc::claim_thread_heap(grant_alloc());
            ::foundation::core::FixedArray<alloc::AddressWord, kBlocks> blocks{};
            for (BlockIndex const index : ::foundation::core::IndexRange<kBlocks>{})
                blocks.set(index,
                           ::foundation::heap::RawHeap::allocate(::foundation::effects::testing::test(), own, kClass));
            ::foundation::heap::RootTesting::wipe_canary(::foundation::effects::testing::test());
            bool const is_flipped =
                ::fixy::pages::with_host_chunk_purger(child, [&child](::fixy::pages::HostChunkPurger& purger) noexcept {
                    while (purger.step(child, alloc::FlipNews::heaps_too).progress == alloc::PurgeProgress::carried) {}
                });
            CRUCIBLE_TEST_ASSERT(child, is_flipped && alloc::alloc_root_.repairs() == 1);
            // Some takes empty the bin, and the next one makes a slow path.
            constexpr std::size_t kMostTakes = 4096;
            for (std::size_t taken = 0; taken < kMostTakes && alloc::alloc_root_.repairs() == 1; ++taken)
                static_cast<void>(
                    ::foundation::heap::RawHeap::allocate(::foundation::effects::testing::test(), own, kClass));
            CRUCIBLE_TEST_ASSERT(child, alloc::alloc_root_.repairs() == 2 && alloc::alloc_root_.live_heaps() == 1);
            ::fixy::BgLoadCtx const bg{::foundation::effects::testing::bg()};
            ::fixy::thread::run_joined(bg, ::fixy::thread::ThreadOptions{}, [blocks] noexcept {
                alloc::HeapState& other = alloc::claim_thread_heap(grant_alloc());
                for (alloc::AddressWord const block : blocks)
                    ::foundation::heap::RawHeap::release_any(::foundation::effects::testing::test(), other, kClass,
                                                             block);
                static_cast<void>(alloc::flush_thread_outbox(grant_alloc()));
            }).expect("the host starts the thread of the test");
            CRUCIBLE_TEST_ASSERT(child, alloc::alloc_root_.dropped_blocks() == 0);
            ::foundation::core::fatal("the purger of the child left the repair to its heap");
        },
        "the purger of the child left the repair to its heap");
    pass(test, "  purger_of_a_child_repairs_nothing: PASSED\n");
}

// The gates of a child with no hook in which a new thread makes the first slow path.  Each start and each join of a
// thread can enter the heap of its caller, and that repairs too.  So the new thread starts before the wipe of the
// canary, and the thread that forked joins after the repair.
constinit ::foundation::core::Atomic<std::uint32_t> is_canary_wiped{0};
constinit ::foundation::core::Atomic<std::uint32_t> is_sealed{0};
constinit ::foundation::core::Atomic<std::uint32_t> is_end_due{0};
constinit ::foundation::core::Atomic<std::uint32_t> is_forked_thread_over{0};

void wait_for(::foundation::core::Atomic<std::uint32_t> const& word) noexcept {
    while (word.load_acquire() == 0)
        CRUCIBLE_SPIN_PAUSE;
}

// The claim of the new thread after the wipe, which repairs and seals each heap of the child.
[[nodiscard]] alloc::HeapState& claim_with_the_first_repair() noexcept {
    wait_for(is_canary_wiped);
    CRUCIBLE_FATAL_INVARIANT(alloc::alloc_root_.repairs() == 1);
    alloc::HeapState& claimed = alloc::claim_thread_heap(grant_alloc());
    CRUCIBLE_FATAL_INVARIANT(alloc::alloc_root_.repairs() == 2 && alloc::alloc_root_.live_heaps() == 1);
    return claimed;
}

// Leaves the canary as a fork with no hook does, and waits until the new thread sealed the heap of the caller.
void wipe_and_wait_for_the_seal() noexcept {
    ::foundation::heap::RootTesting::wipe_canary(::foundation::effects::testing::test());
    is_canary_wiped.store_release(1);
    wait_for(is_sealed);
}

// A child with no hook in which a new thread makes the first slow path.  The new thread holds no heap, so its repair
// seals the heap of the thread that forked.  Then it frees blocks of that heap.  The first tick of the forked thread
// ends the seal, and its heap has each block back.
void frees_into_the_sealed_heap_of_a_live_thread_come_home(TestRunnerCtx const& test) {
    expect_dies(
        test,
        [] noexcept {
            TestRunnerCtx const child{::foundation::effects::testing::test()};
            constexpr std::size_t kBlocks = 1000;
            using BlockIndex = ::foundation::core::Index<kBlocks>;
            alloc::HeapState& own = alloc::claim_thread_heap(grant_alloc());
            own.flush_bins();
            std::size_t const taken_before = own.census().taken_slots().raw();
            ::foundation::core::FixedArray<alloc::AddressWord, kBlocks> blocks{};
            for (BlockIndex const index : ::foundation::core::IndexRange<kBlocks>{})
                blocks.set(index,
                           ::foundation::heap::RawHeap::allocate(::foundation::effects::testing::test(), own, kClass));
            ::fixy::BgLoadCtx const bg{::foundation::effects::testing::bg()};
            auto freeing = ::fixy::thread::mint_owned_thread(bg, ::fixy::thread::ThreadOptions{}, [blocks] noexcept {
                               alloc::HeapState& other = claim_with_the_first_repair();
                               for (alloc::AddressWord const block : blocks)
                                   ::foundation::heap::RawHeap::release_any(::foundation::effects::testing::test(),
                                                                            other, kClass, block);
                               static_cast<void>(alloc::flush_thread_outbox(grant_alloc()));
                               is_sealed.store_release(1);
                               wait_for(is_end_due);
                           }).expect("the host starts the thread of the test");
            wipe_and_wait_for_the_seal();
            CRUCIBLE_TEST_ASSERT(child, alloc::alloc_root_.repairs() == 2 && alloc::alloc_root_.dropped_blocks() == 0);
            // Each refill of the bin is one slow path, and the takes go on until the tick counts this heap as held.
            constexpr std::size_t kMostTakes = std::size_t{1} << 20;
            std::size_t kept = 0;
            for (; kept < kMostTakes && alloc::alloc_root_.live_heaps() == 1; ++kept)
                static_cast<void>(
                    ::foundation::heap::RawHeap::allocate(::foundation::effects::testing::test(), own, kClass));
            CRUCIBLE_TEST_ASSERT(child, alloc::alloc_root_.live_heaps() == 2);
            is_end_due.store_release(1);
            std::move(freeing).join();
            CRUCIBLE_TEST_ASSERT(child, alloc::alloc_root_.live_heaps() == 1);
            own.flush_bins();
            CRUCIBLE_TEST_ASSERT(child, own.census().taken_slots().raw() == taken_before + kept);
            ::foundation::core::fatal("the sealed heap has each block back");
        },
        "the sealed heap has each block back");
    pass(test, "  frees_into_the_sealed_heap_of_a_live_thread_come_home: PASSED\n");
}

// Takes a block on the calling thread, which another thread then frees.
void free_on_another_thread(::fixy::thread::ThreadOptions const& one_cpu) noexcept {
    ::fixy::BgLoadCtx const bg{::foundation::effects::testing::bg()};
    alloc::AddressWord const block = ::foundation::heap::RawHeap::allocate(
        ::foundation::effects::testing::test(), alloc::claim_thread_heap(grant_alloc()), kClass);
    ::fixy::thread::run_joined(bg, one_cpu, [block] noexcept {
        ::foundation::heap::RawHeap::release_any(::foundation::effects::testing::test(),
                                                 alloc::claim_thread_heap(grant_alloc()), kClass, block);
        static_cast<void>(alloc::flush_thread_outbox(grant_alloc()));
    }).expect("the host starts the thread that frees");
}

// A forked thread that ends before its first tick, after the repair of a new thread sealed its heap.  The detach ends
// the seal, so the count of the held heaps is right, and the thread that adopts the heap gets its blocks back.
void sealed_heap_of_an_ending_thread_is_no_sealed_orphan(TestRunnerCtx const& test) {
    ::fixy::thread::ThreadOptions const one_cpu = options_on_this_cpu();
    expect_dies(
        test,
        [one_cpu] noexcept {
            TestRunnerCtx const child{::foundation::effects::testing::test()};
            ::fixy::BgLoadCtx const bg{::foundation::effects::testing::bg()};
            auto forked = ::fixy::thread::mint_owned_thread(bg, one_cpu, [one_cpu] noexcept {
                              static_cast<void>(alloc::claim_thread_heap(grant_alloc()));
                              ::fixy::BgLoadCtx const own_bg{::foundation::effects::testing::bg()};
                              auto sealing = ::fixy::thread::mint_owned_thread(own_bg, one_cpu, [] noexcept {
                                                 static_cast<void>(claim_with_the_first_repair());
                                                 is_sealed.store_release(1);
                                             }).expect("the host starts the thread that seals");
                              wipe_and_wait_for_the_seal();
                              std::move(sealing).join();
                              CRUCIBLE_FATAL_INVARIANT(alloc::alloc_root_.live_heaps() == 0);
                              is_forked_thread_over.store_release(1);
                          }).expect("the host starts the thread that forked");
            wait_for(is_forked_thread_over);
            std::move(forked).join();
            CRUCIBLE_TEST_ASSERT(child, alloc::alloc_root_.repairs() == 2 && alloc::alloc_root_.live_heaps() == 0);
            std::uint32_t const claimed = alloc::alloc_root_.claimed_heaps();
            ::fixy::thread::run_joined(bg, one_cpu, [one_cpu] noexcept {
                free_on_another_thread(one_cpu);
            }).expect("the host starts the thread that adopts");
            // The two heaps of the last threads are the two orphans, so no claim took a fresh slot.
            CRUCIBLE_TEST_ASSERT(child, alloc::alloc_root_.claimed_heaps() == claimed);
            CRUCIBLE_TEST_ASSERT(child, alloc::alloc_root_.dropped_blocks() == 0);
            ::foundation::core::fatal("the ended thread left a whole heap");
        },
        "the ended thread left a whole heap");
    pass(test, "  sealed_heap_of_an_ending_thread_is_no_sealed_orphan: PASSED\n");
}

}  // namespace

int main() {
    TestRunnerCtx const test{::foundation::effects::testing::test()};
    child_of_a_fork_during_the_init_ends(test);
    child_hook_repairs_at_the_fork(test);
    wiped_canary_repairs_at_the_next_claim(test);
    free_into_a_sealed_heap_is_dropped(test);
    purger_of_a_child_repairs_nothing(test);
    frees_into_the_sealed_heap_of_a_live_thread_come_home(test);
    sealed_heap_of_an_ending_thread_is_no_sealed_orphan(test);
    pass(test, "test_alloc_fork: PASSED\n");
    return 0;
}
