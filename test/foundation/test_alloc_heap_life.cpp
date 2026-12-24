// The life of a heap of foundation/alloc/Root.h: the duty of a thread of the
// thread door, the exit hook of a foreign thread, the orphan stacks and the
// adoption of an orphan.
//
//   - 100,032 threads of the thread door, 64 at a time, each take a block and
//     free the block of a thread of the batch before, so most frees reach an
//     orphan heap.  The ThreadSanitizer build runs 1,024 of them.  The heap
//     table takes at most 73 fresh slots for each node, and after the last
//     join the count of the held heaps is the count before the run.
//   - A live thread takes the chunks that an ended thread gave back.
//   - Four threads live at one time, and in each round another one takes 16
//     MiB.  The chunks of a round serve the next one, when the owner frees the
//     blocks and when another thread frees them after its end.  The case says
//     nothing about a live thread, which gives its empty chunks back only at a
//     tick with a surplus of them.
//   - A remote free into an orphan waits in its inbox.  The next thread on
//     the CPU of the orphan adopts the heap and holds the block again.
//   - The next thread on the CPU of an orphan counts the slow paths of the heap
//     from its own claim, so its ticks come at the same calls.
//   - 300 threads that each end before their first tick commit no more chunks than
//     the first one, and a live thread takes their chunks after them.
//   - A thread that the base does not start claims its heap with the exit
//     hook, and the end of the thread detaches the heap.
//   - An object of such a thread that is older than the claim ends after the
//     detach.  Its destructor releases a block and takes one: it claims a heap
//     again, and the hook of that claim detaches it.
//   - A HeapScope opens a lend of its heap for the time of its body.
//   - In a child process, a detach while a scope of the heap is open dies.

#include <foundation/alloc/HeapState.h>
#include <foundation/alloc/Layout.h>
#include <foundation/alloc/Root.h>
#include <foundation/heap/HeapScope.h>
#include <foundation/heap/RawHeap.h>
#include <foundation/heap/RootTesting.h>

#include <fixy/Core.h>
#include <fixy/Ctx.h>
#include <fixy/check/Check.h>
#include <fixy/os/ThreadTasks.h>
#include <foundation/Quarantine.h>
#include <foundation/algebra/lattices/AffinityLattice.h>
#include <foundation/effects/Effect.h>

#include <cstddef>
#include <cstdint>
#include <utility>

namespace {

namespace alloc = ::foundation::alloc;
namespace core = ::foundation::core;

using ::fixy::TestRunnerCtx;
using ::fixy::check::expect_dies;
using ::fixy::check::pass;
using ::foundation::algebra::lattices::AffinityMask;

// The allocation capability of the test, for each claim of a heap.
[[nodiscard]] ::foundation::core::Alloc grant_alloc() noexcept { return ::foundation::effects::testing::test().alloc; }

// The raw doors of the engine for the test (foundation/heap/RawHeap.h).
[[nodiscard]] alloc::AddressWord allocate_raw(alloc::HeapState& heap, alloc::SizeClass size_class) noexcept {
    return ::foundation::heap::RawHeap::allocate(::foundation::effects::testing::test(), heap, size_class);
}
void release_raw(alloc::HeapState& heap, alloc::SizeClass size_class, alloc::AddressWord block) noexcept {
    ::foundation::heap::RawHeap::release(::foundation::effects::testing::test(), heap, size_class, block);
}
void release_any_raw(alloc::HeapState& heap, alloc::SizeClass size_class, alloc::AddressWord block) noexcept {
    ::foundation::heap::RawHeap::release_any(::foundation::effects::testing::test(), heap, size_class, block);
}

// The class of each block of the tests.
constexpr alloc::SizeClass kClass = alloc::SizeClass::constant<4>();

// The facts of one run on a thread that the base does not start.  The join
// of the thread orders its writes before each read of the test.
struct ForeignRun {
    bool has_heap = false;
    bool is_hooked = false;
    std::uint32_t live_heaps = 0;
};

constinit ForeignRun foreign_run{};

}  // namespace

CRUCIBLE_I_KNOW_WHAT_IM_DOING("ORACLE[foreign-thread]: a thread that the base does not start, as a thread of the host of the vessel is")
#include <pthread.h>

namespace {

// The first CPU of the mask of the calling thread, or CPU 0 when the C
// library gives no mask.
[[nodiscard]] std::uint16_t first_cpu_of_caller() noexcept {
    ::cpu_set_t set{};
    if (::pthread_getaffinity_np(::pthread_self(), sizeof(set), &set) != 0) return 0;
    for (std::size_t cpu = 0; cpu < std::size_t{CPU_SETSIZE}; ++cpu) {
        if (CPU_ISSET(cpu, &set)) return core::narrow<std::uint16_t>(cpu).value_or(std::uint16_t{0});
    }
    return 0;
}

// A foreign thread claims its heap through a free and an allocation, and
// reads who ends its heap into foreign_run.
void claim_on_foreign_thread() noexcept {
    alloc::HeapState& heap = alloc::thread_heap(grant_alloc());
    release_raw(heap, kClass, allocate_raw(heap, kClass));
    foreign_run.has_heap = !alloc::is_sentinel(alloc::current_heap());
    foreign_run.is_hooked = alloc::tls_heap_end_ == alloc::ThreadHeapEnd::exit_hook;
    foreign_run.live_heaps = alloc::alloc_root_.live_heaps();
}

// The facts of the end of a thread_local object that is older than the claim of
// its thread.  The join of the thread orders its writes before each read of the
// test.
struct LateEnd {
    bool had_sentinel = false;
    bool has_heap = false;
    bool is_hooked = false;
};

constinit LateEnd late_end{};

// An object of a thread that takes a block at the claim of its heap and releases
// it at its own end.  The C library ends the objects of a thread in the reverse
// order of their start, so an object that is older than the claim ends after the
// exit hook of the claim.
struct OlderThanTheClaim {
    alloc::AddressWord block{};
    ~OlderThanTheClaim() {
        late_end.had_sentinel = &alloc::current_front() == &alloc::sentinel_front_;
        release_any_raw(alloc::current_heap(), kClass, block);
        alloc::AddressWord const next = allocate_raw(alloc::current_heap(), kClass);
        release_any_raw(alloc::current_heap(), kClass, next);
        late_end.has_heap = !alloc::is_sentinel(alloc::current_front());
        late_end.is_hooked = alloc::tls_heap_end_ == alloc::ThreadHeapEnd::exit_hook;
    }
};

// A foreign thread starts the object, and then claims its heap with the take of
// the block that the object keeps.
void keep_a_block_past_the_detach() noexcept {
    thread_local OlderThanTheClaim older{};
    older.block = allocate_raw(alloc::current_heap(), kClass);
}

// A foreign thread takes the duty of its heap, opens a lend of a scope of
// the heap, and ends the duty in the lend.
void end_the_duty_in_a_scope() noexcept {
    alloc::ThreadHeapDuty duty = alloc::begin_thread_heap();
    alloc::HeapState& heap = alloc::thread_heap(grant_alloc());
    auto const lend = heap.lend_to_scope();
    static_cast<alloc::ThreadHeapDuty&&>(duty).end();
}

// The entry of a thread of the C library, which runs Body.  The C library fixes
// its signature, so each body of the test goes through this one entry.
template <auto Body>
void* enter_foreign_thread(void* /*argument*/) noexcept {
    Body();
    return nullptr;
}

// Runs Body on a thread of the C library, and joins it.  The test ends when the C
// library starts no thread.
template <auto Body>
void run_on_foreign_thread() noexcept {
    ::pthread_t thread{};
    if (::pthread_create(&thread, nullptr, &enter_foreign_thread<Body>, nullptr) != 0) {
        core::fatal("the C library starts no thread for the test");
    }
    static_cast<void>(::pthread_join(thread, nullptr));
}

}  // namespace
CRUCIBLE_END_I_KNOW_WHAT_IM_DOING

namespace {

// The value of body, which runs on a thread of the thread door with the
// options, and the call joins it.
template <class Body>
[[nodiscard]] auto on_door_thread(::fixy::thread::ThreadOptions const& options, Body body) {
    ::fixy::BgLoadCtx const bg{::foundation::effects::testing::bg()};
    auto const values =
        ::fixy::thread::run_joined(bg, options, std::move(body)).expect("the host starts the thread of the test");
    return values.at(::fixy::index<0>());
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
        alloc::HeapState& heap = alloc::thread_heap(grant_alloc());
        KeptSlot const slot{core::StaticIndex<Starter * kBatchThreads + Index>{}};
        release_any_raw(heap, kClass, kept.blocks.at(slot));
        kept.blocks.set(slot, allocate_raw(heap, kClass));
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
    alloc::HeapState& own = alloc::thread_heap(grant_alloc());
    Kept kept{};
    for (KeptSlot const slot : core::IndexRange<kKeptBlocks>{}) {
        kept.blocks.set(slot, allocate_raw(own, kClass));
    }
    std::uint32_t const claimed_before = alloc::alloc_root_.claimed_heaps();
    std::uint32_t const live_before = alloc::alloc_root_.live_heaps();
    run_starters(kept, thread_list_t<kStarters>{});
    for (KeptSlot const slot : core::IndexRange<kKeptBlocks>{}) {
        release_any_raw(own, kClass, kept.blocks.at(slot));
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

// The block of an ended thread and the owner entry of its heap.
struct EndedBlock {
    alloc::AddressWord block{};
    alloc::ChunkOwner owner = alloc::ChunkOwner::none;
};

// True when no slot of the heap is taken after a drain and a flush of the
// bins.
[[nodiscard]] bool holds_each_block(alloc::HeapState& heap) noexcept {
    heap.flush_bins();
    alloc::HeapCensus const census = heap.census();
    return census.taken_slots().raw() == 0 && census.binned_blocks().raw() == 0;
}

void remote_free_into_an_orphan_reaches_its_adopter(TestRunnerCtx const& test) {
    ::fixy::thread::ThreadOptions const pinned{.affinity = AffinityMask::single(first_cpu_of_caller())};
    EndedBlock const ended = on_door_thread(pinned, [] noexcept {
        alloc::HeapState& heap = alloc::thread_heap(grant_alloc());
        alloc::AddressWord const block = allocate_raw(heap, kClass);
        heap.flush_bins();
        bool const takes_only_the_block = heap.census().taken_slots().raw() == 1;
        return takes_only_the_block ? EndedBlock{.block = block, .owner = heap.self()} : EndedBlock{};
    });
    CRUCIBLE_TEST_ASSERT(test, ended.owner != alloc::ChunkOwner::none);
    alloc::HeapState& own = alloc::thread_heap(grant_alloc());
    release_any_raw(own, kClass, ended.block);
    own.flush_outbox();
    bool const is_home = on_door_thread(pinned, [ended] noexcept {
        alloc::HeapState& heap = alloc::thread_heap(grant_alloc());
        return heap.self() == ended.owner && holds_each_block(heap);
    });
    CRUCIBLE_TEST_ASSERT(test, is_home);
    pass(test, "  remote_free_into_an_orphan_reaches_its_adopter: PASSED\n");
}

// The heap of a thread, and its count of the slow paths before and after the same
// calls.
struct TickRun {
    alloc::ChunkOwner owner = alloc::ChunkOwner::none;
    std::uint64_t at_start = 0;
    std::uint64_t at_end = 0;
};

// Two threads on one CPU hold one heap, one after the other, and make the same
// calls.  The heap counts the slow paths of each one from its claim, so its ticks
// come at the same calls.  With one count for both, the ticks of the second thread
// would come at the calls that the first one left.
void adopted_heap_counts_from_its_claim(TestRunnerCtx const& test) {
    ::fixy::thread::ThreadOptions const pinned{.affinity = AffinityMask::single(first_cpu_of_caller())};
    auto const run = [] noexcept {
        alloc::HeapState& heap = alloc::thread_heap(grant_alloc());
        constexpr std::size_t kTaken = 3 * std::size_t{alloc::bin_capacity(kClass)};
        TickRun counts{.owner = heap.self(), .at_start = heap.ticks().word()};
        core::FixedArray<alloc::AddressWord, kTaken> blocks{};
        for (core::Index<kTaken> const index : core::IndexRange<kTaken>{})
            blocks.set(index, allocate_raw(heap, kClass));
        for (core::Index<kTaken> const index : core::IndexRange<kTaken>{})
            release_raw(heap, kClass, blocks.at(index));
        counts.at_end = heap.ticks().word();
        return counts;
    };
    TickRun const first = on_door_thread(pinned, run);
    TickRun const second = on_door_thread(pinned, run);
    CRUCIBLE_TEST_ASSERT(test, first.owner != alloc::ChunkOwner::none && first.owner == second.owner);
    CRUCIBLE_TEST_ASSERT(test, first.at_end > first.at_start);
    CRUCIBLE_TEST_ASSERT(test, second.at_start == first.at_start && second.at_end == first.at_end);
    pass(test, "  adopted_heap_counts_from_its_claim: PASSED\n");
}

// The chunks of the host window below the claim index: each one is committed.
[[nodiscard]] std::size_t count_claimed_chunks() noexcept {
    std::size_t claimed = 0;
    ::foundation::heap::RootTesting::with_host_source(
        ::foundation::effects::testing::test(),
        [&claimed](alloc::ChunkSource& source) noexcept { claimed = source.claimed_chunks().raw(); });
    return claimed;
}

// The class of a block that is a whole chunk, and the chunks of one short thread.
constexpr alloc::SizeClass kWholeChunk = alloc::SizeClass::constant<alloc::kSizeClassCount>();
constexpr std::size_t kShortThreadChunks = 8;

// Takes kShortThreadChunks whole chunks into the heap, and gives each one back.  The
// result is the count of the slow paths of the heap.
[[nodiscard]] std::uint64_t take_and_free_chunks(alloc::HeapState& heap) noexcept {
    core::FixedArray<alloc::AddressWord, kShortThreadChunks> blocks{};
    for (core::Index<kShortThreadChunks> const index : core::IndexRange<kShortThreadChunks>{})
        blocks.set(index, allocate_raw(heap, kWholeChunk));
    for (core::Index<kShortThreadChunks> const index : core::IndexRange<kShortThreadChunks>{})
        release_raw(heap, kWholeChunk, blocks.at(index));
    return heap.ticks().word();
}

// The counts of the test below.
struct ShortThreadRun {
    std::uint64_t most_slow_paths = 0;
    std::size_t after_first_thread = 0;
    std::size_t after_last_thread = 0;
    std::size_t after_live_thread = 0;
};

// 300 threads run one after the other.  Each one fills and empties eight chunks and
// ends before its first tick, so no tick gives a chunk back.  The end of each thread
// gives its empty chunks to the source (free_holder of
// src/foundation/alloc/Root.cpp).  A live thread with a heap of its own then takes
// eight chunks, and the window commits none for them.  The live thread first takes
// each chunk that the source holds from before, so only the short threads can give it
// the eight.
void short_threads_leave_their_chunks_to_others(TestRunnerCtx const& test) {
    constexpr std::size_t kThreads = 300;
    constexpr std::size_t kMostStock = 512;
    ::fixy::thread::ThreadOptions const pinned{.affinity = AffinityMask::single(first_cpu_of_caller())};
    ShortThreadRun const run = on_door_thread(pinned, [pinned] noexcept {
        alloc::HeapState& heap = alloc::thread_heap(grant_alloc());
        core::FixedList<alloc::AddressWord, kMostStock> stock{};
        std::size_t const committed = count_claimed_chunks();
        while (count_claimed_chunks() == committed) {
            static_cast<void>(stock.append(allocate_raw(heap, kWholeChunk)).expect("the source holds few chunks"));
        }
        ShortThreadRun counts{};
        for (std::size_t index = 0; index < kThreads; ++index) {
            std::uint64_t const slow_paths =
                on_door_thread(pinned, [] noexcept { return take_and_free_chunks(alloc::thread_heap(grant_alloc())); });
            counts.most_slow_paths = core::max(counts.most_slow_paths, slow_paths);
            if (index == 0) counts.after_first_thread = count_claimed_chunks();
        }
        counts.after_last_thread = count_claimed_chunks();
        static_cast<void>(take_and_free_chunks(heap));
        counts.after_live_thread = count_claimed_chunks();
        for (auto const block : stock.view())
            release_raw(heap, kWholeChunk, block);
        return counts;
    });
    CRUCIBLE_TEST_ASSERT(test, run.most_slow_paths != 0 && run.most_slow_paths < alloc::kHeapTickPeriod);
    CRUCIBLE_TEST_ASSERT(test, run.after_last_thread == run.after_first_thread);
    CRUCIBLE_TEST_ASSERT(test, run.after_live_thread == run.after_last_thread);
    pass(test, "  short_threads_leave_their_chunks_to_others: {} chunks after 1 thread and after {}\n",
         run.after_first_thread, kThreads);
}

// The threads that live at one time in a round of the chunk test.  Each one
// holds a heap, and one of them does the work of the round.
constexpr std::uint32_t kRoles = 4;

// The work of a round: 16 MiB in blocks of each kind of slab.
template <std::size_t Bytes>
constexpr alloc::SizeClass kClassOf =
    alloc::class_for(alloc::Layout::of_bytes<Bytes, 16>()).expect("the size has a class");
struct WorkShare {
    alloc::SizeClass size_class;
    std::size_t block_bytes = 0;
    std::size_t blocks = 0;
};
constexpr core::FixedArray<WorkShare, 4> kWork{
    WorkShare{kClassOf<1024>, 1024, 2048},
    WorkShare{kClassOf<std::size_t{16} << 10>, std::size_t{16} << 10, 128},
    WorkShare{kClassOf<std::size_t{512} << 10>, std::size_t{512} << 10, 8},
    WorkShare{kClassOf<std::size_t{2} << 20>, std::size_t{2} << 20, 4},
};
constexpr std::size_t kWorkBlocks = 2048 + 128 + 8 + 4;
constexpr std::size_t kWorkChunks = (std::size_t{16} << 20) >> alloc::kChunkShift;

struct WorkBlocks {
    core::FixedArray<alloc::AddressWord, kWorkBlocks> words{};
};

// Calls body(size_class, index) for each block of the work, in one order.
template <class Body>
void for_each_block(Body const& body) noexcept {
    std::size_t next = 0;
    for (WorkShare const& share : kWork.view()) {
        for (std::size_t block = 0; block < share.blocks; ++block) {
            body(share.size_class, core::Index<kWorkBlocks>::check(next).expect("the counts give kWorkBlocks blocks"));
            ++next;
        }
    }
}

void free_work(alloc::HeapState& heap, WorkBlocks const& work) noexcept {
    for_each_block([&heap, &work](alloc::SizeClass size_class, core::Index<kWorkBlocks> index) noexcept {
        release_any_raw(heap, size_class, work.words.at(index));
    });
}

// Who frees the blocks of a round.
enum class FreedBy : std::uint8_t {
    // The thread that took them, before its end.
    its_owner,
    // The thread of the test, after the end of the owner.
    another_thread,
};

// Runs the threads from Depth on, each inside the one before, so each of them
// holds its heap at the start of the next.  The thread of the depth heavy does
// the work after the threads inside it ended.  Gives the blocks of the work.
template <std::uint32_t Depth>
[[nodiscard]] WorkBlocks run_roles(::fixy::thread::ThreadOptions const& pinned, std::uint32_t heavy, FreedBy freed_by) {
    return on_door_thread(pinned, [pinned, heavy, freed_by] noexcept {
        alloc::HeapState& heap = alloc::thread_heap(grant_alloc());
        WorkBlocks work{};
        if constexpr (Depth + 1 < kRoles) work = run_roles<Depth + 1>(pinned, heavy, freed_by);
        if (heavy != Depth) return work;
        for_each_block([&heap, &work](alloc::SizeClass size_class, core::Index<kWorkBlocks> index) noexcept {
            work.words.set(index, allocate_raw(heap, size_class));
        });
        if (freed_by == FreedBy::its_owner) free_work(heap, work);
        return work;
    });
}

// The work moves to another role in each round, so each round gives it to
// another heap.  The chunks of an ended thread serve the next round, so the
// blocks of all rounds lie in the chunks of about one round.  A heap that keeps
// its empty chunks to the end of the process needs them for each role.  A claim
// that leaves the blocks of its inbox there needs them for two rounds.
void ended_threads_give_their_chunks_back(TestRunnerCtx const& test, FreedBy freed_by) {
    ::fixy::thread::ThreadOptions const pinned{.affinity = AffinityMask::single(first_cpu_of_caller())};
    // This thread claims its heap before the first round.  A claim after a
    // round would adopt the heap of an ended thread of the round, and a live
    // thread keeps its empty chunks until a tick.
    alloc::HeapState& own = alloc::thread_heap(grant_alloc());
    std::uint64_t lowest = ~std::uint64_t{0};
    std::uint64_t highest = 0;
    for (std::uint32_t round = 0; round < 3 * kRoles; ++round) {
        WorkBlocks const work = run_roles<0>(pinned, round % kRoles, freed_by);
        for (alloc::AddressWord const block : work.words.view()) {
            std::uint64_t const chunk = static_cast<std::uint64_t>(block) >> alloc::kChunkShift;
            lowest = core::min(lowest, chunk);
            highest = core::max(highest, chunk);
        }
        if (freed_by == FreedBy::its_owner) continue;
        free_work(own, work);
        // The blocks of the large runs come last, and each one goes to its
        // owner at once.  The open envelopes hold the two smaller classes.
        CRUCIBLE_TEST_ASSERT(test, own.census().open_envelopes().raw() <= 2);
        own.flush_outbox();
    }
    std::uint64_t const chunks = highest - lowest + 1;
    pass(test, "  ended_threads_give_their_chunks_back: {} chunks for {} of work\n", chunks, kWorkChunks);
    // A heap that keeps the chunks of its last round needs at least the chunks
    // of two rounds.
    CRUCIBLE_TEST_ASSERT(test, chunks < 2 * kWorkChunks);
}

// The chunk of each block of the work that the heap takes, and then frees.
struct ChunkRange {
    std::uint64_t lowest = ~std::uint64_t{0};
    std::uint64_t highest = 0;
};
[[nodiscard]] ChunkRange take_and_free_work(alloc::HeapState& heap) noexcept {
    WorkBlocks work{};
    ChunkRange range{};
    for_each_block([&heap, &work, &range](alloc::SizeClass size_class, core::Index<kWorkBlocks> index) noexcept {
        alloc::AddressWord const block = allocate_raw(heap, size_class);
        std::uint64_t const chunk = static_cast<std::uint64_t>(block) >> alloc::kChunkShift;
        range.lowest = core::min(range.lowest, chunk);
        range.highest = core::max(range.highest, chunk);
        work.words.set(index, block);
    });
    free_work(heap, work);
    return range;
}

// A thread that lives beside the ended one takes its chunks, with no claim of
// a heap between the two.
void live_thread_takes_the_chunks_of_an_ended_one(TestRunnerCtx const& test) {
    ::fixy::thread::ThreadOptions const pinned{.affinity = AffinityMask::single(first_cpu_of_caller())};
    bool const is_same = on_door_thread(pinned, [pinned] noexcept {
        alloc::HeapState& heap = alloc::thread_heap(grant_alloc());
        ChunkRange const ended =
            on_door_thread(pinned, [] noexcept { return take_and_free_work(alloc::thread_heap(grant_alloc())); });
        ChunkRange const live = take_and_free_work(heap);
        return live.lowest >= ended.lowest && live.highest <= ended.highest;
    });
    CRUCIBLE_TEST_ASSERT(test, is_same);
    pass(test, "  live_thread_takes_the_chunks_of_an_ended_one: PASSED\n");
}

void foreign_thread_ends_its_heap_at_its_end(TestRunnerCtx const& test) {
    std::uint32_t const live_before = alloc::alloc_root_.live_heaps();
    run_on_foreign_thread<&claim_on_foreign_thread>();
    CRUCIBLE_TEST_ASSERT(test,
                         foreign_run.has_heap && foreign_run.is_hooked && foreign_run.live_heaps == live_before + 1);
    CRUCIBLE_TEST_ASSERT(test, alloc::alloc_root_.live_heaps() == live_before);
    // A thread of the door holds its duty, so its claim registers no hook.
    bool const is_duty = on_door_thread(::fixy::thread::ThreadOptions{}, [] noexcept {
        static_cast<void>(alloc::thread_heap(grant_alloc()));
        return alloc::tls_heap_end_ == alloc::ThreadHeapEnd::duty;
    });
    CRUCIBLE_TEST_ASSERT(test, is_duty && alloc::alloc_root_.live_heaps() == live_before);
    pass(test, "  foreign_thread_ends_its_heap_at_its_end: PASSED\n");
}

// The destructor finds the sentinel front, so its release and its take claim a
// heap one more time, and the hook of that claim detaches the heap.
void object_older_than_the_claim_ends_after_the_detach(TestRunnerCtx const& test) {
    std::uint32_t const live_before = alloc::alloc_root_.live_heaps();
    run_on_foreign_thread<&keep_a_block_past_the_detach>();
    CRUCIBLE_TEST_ASSERT(test, late_end.had_sentinel && late_end.has_heap && late_end.is_hooked);
    CRUCIBLE_TEST_ASSERT(test, alloc::alloc_root_.live_heaps() == live_before);
    pass(test, "  object_older_than_the_claim_ends_after_the_detach: PASSED\n");
}

void scope_lends_its_heap(TestRunnerCtx const& test) {
    bool const is_lent = on_door_thread(::fixy::thread::ThreadOptions{}, [] noexcept {
        bool const is_open_inside = ::foundation::heap::mint_heap_scope(
            ::foundation::effects::testing::test().alloc,
            [](auto& /*scope*/) noexcept { return alloc::current_heap().has_open_scope(); });
        return is_open_inside && !alloc::current_heap().has_open_scope();
    });
    CRUCIBLE_TEST_ASSERT(test, is_lent);
    pass(test, "  scope_lends_its_heap: PASSED\n");
}

void detach_in_an_open_scope_dies(TestRunnerCtx const& test) {
    expect_dies(
        test, [] noexcept { run_on_foreign_thread<&end_the_duty_in_a_scope>(); },
        "while a HeapScope of the heap was open");
    pass(test, "  detach_in_an_open_scope_dies: PASSED\n");
}

}  // namespace

int main() {
    TestRunnerCtx const test{::foundation::effects::testing::test()};
    // First, while the window has no dirty chunk of another case.
    live_thread_takes_the_chunks_of_an_ended_one(test);
    ended_threads_give_their_chunks_back(test, FreedBy::its_owner);
    ended_threads_give_their_chunks_back(test, FreedBy::another_thread);
    threads_reuse_the_heaps_of_ended_threads(test);
    remote_free_into_an_orphan_reaches_its_adopter(test);
    adopted_heap_counts_from_its_claim(test);
    short_threads_leave_their_chunks_to_others(test);
    foreign_thread_ends_its_heap_at_its_end(test);
    object_older_than_the_claim_ends_after_the_detach(test);
    scope_lends_its_heap(test);
    detach_in_an_open_scope_dies(test);
    pass(test, "test_alloc_heap_life: PASSED\n");
    return 0;
}
