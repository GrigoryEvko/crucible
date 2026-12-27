// The count of the held memory of the allocator (foundation/alloc/HeldMemory.h): the bytes that the purge
// can give back.
//
//   - A span counts from its take to the purge.  The end of the span changes nothing, and the purge takes its
//     bytes out of the count.
//   - A take of a purged span counts its bytes again.
//   - A span past the largest class does not count, because its end unmaps it.
//   - Four threads take and end spans and blocks at the same time.  When they ended and the purge ran, the
//     count is the one of before.  Four more threads take the purged chunks and spans, and the count comes back
//     again.  So no take and no return counts two times or not at all.
//
// Each case purges both generations of the process first, so it starts from the memory that no purge
// returns.

#include <foundation/alloc/HeldMemory.h>

#include <fixy/Core.h>
#include <fixy/Ctx.h>
#include <fixy/check/Check.h>
#include <fixy/os/ChunkPurger.h>
#include <fixy/os/ThreadTasks.h>
#include <foundation/alloc/HeapState.h>
#include <foundation/alloc/Layout.h>
#include <foundation/alloc/Root.h>
#include <foundation/alloc/Spans.h>
#include <foundation/core/List.h>
#include <foundation/core/MemoryRuns.h>
#include <foundation/effects/Effect.h>
#include <foundation/heap/RawHeap.h>
#include <foundation/os/PageSource.h>

#include <cstddef>
#include <cstdint>

namespace {

namespace alloc = ::foundation::alloc;
namespace core = ::foundation::core;
namespace eff = ::foundation::effects;
namespace heap = ::foundation::heap;
namespace os = ::foundation::os;
namespace pages = ::fixy::pages;
using ::fixy::check::pass;

constexpr ::fixy::TestRunnerCtx kTest{eff::testing::test()};
constexpr std::size_t kMebibyte = std::size_t{1} << 20;

static_assert(alignof(alloc::HeldMemory) == 64 && sizeof(alloc::HeldMemory) == 64,
              "a take of one thread must not slow down a read of an object beside the count");

[[nodiscard]] std::size_t held_bytes() noexcept { return alloc::process_held_memory.held().raw(); }

// Two flips of the purge of the host, so each free page goes back.
void purge_each_free_page() noexcept {
    auto purger = pages::mint_host_chunk_purger(kTest, pages::kHostChunkDecay).expect("no other purger lives");
    static_cast<void>(purger->trim(kTest));
}

[[nodiscard]] alloc::NodeSpan take_span(std::size_t bytes) noexcept {
    return alloc::mint_node_span(eff::testing::test().alloc,
                                 alloc::SpanRequest{::fixy::ByteCount{bytes}, os::Placement{}})
        .expect("the host maps a span of the test");
}

void span_counts_from_its_take_to_the_purge() noexcept {
    purge_each_free_page();
    std::size_t const before = held_bytes();
    {
        alloc::NodeSpan const span = take_span(4 * kMebibyte);
        CRUCIBLE_TEST_ASSERT(kTest, held_bytes() == before + 4 * kMebibyte);
        purge_each_free_page();
        CRUCIBLE_TEST_ASSERT(kTest, held_bytes() == before + 4 * kMebibyte);
    }
    CRUCIBLE_TEST_ASSERT(kTest, held_bytes() == before + 4 * kMebibyte);
    purge_each_free_page();
    CRUCIBLE_TEST_ASSERT(kTest, held_bytes() == before);
    {
        alloc::NodeSpan const again = take_span(4 * kMebibyte);
        CRUCIBLE_TEST_ASSERT(kTest, held_bytes() == before + 4 * kMebibyte);
    }
    purge_each_free_page();
    CRUCIBLE_TEST_ASSERT(kTest, held_bytes() == before);
    pass(kTest, "  span_counts_from_its_take_to_the_purge: PASSED\n");
}

void span_past_the_largest_class_does_not_count() noexcept {
    purge_each_free_page();
    std::size_t const before = held_bytes();
    {
        // The test writes no byte of the span, so it takes address space alone.
        alloc::NodeSpan const span = take_span(1026 * kMebibyte);
        CRUCIBLE_TEST_ASSERT(kTest, held_bytes() == before);
    }
    CRUCIBLE_TEST_ASSERT(kTest, held_bytes() == before);
    pass(kTest, "  span_past_the_largest_class_does_not_count: PASSED\n");
}

// The blocks of one round fill more than one chunk.
constexpr alloc::SizeClass kClass = alloc::SizeClass::constant<48>();
constexpr std::size_t kBlocks = 64;

void take_and_give_blocks() noexcept {
    alloc::HeapState& own = alloc::thread_heap(eff::testing::test().alloc);
    core::FixedList<alloc::AddressWord, kBlocks> blocks{};
    for (std::size_t taken = 0; taken < kBlocks; ++taken)
        static_cast<void>(blocks.append(heap::RawHeap::allocate(eff::testing::test(), own, kClass)).expect("room"));
    for (alloc::AddressWord const block : blocks)
        heap::RawHeap::release(eff::testing::test(), own, kClass, block);
}

void take_and_give_spans() noexcept {
    alloc::NodeSpan first = take_span(3 * kMebibyte);
    alloc::NodeSpan const second = take_span(9 * kMebibyte);
    core::fill(first.view(), std::uint8_t{1});
}

void run_four_threads() noexcept {
    constexpr std::uint32_t kRounds = 50;
    auto const work = [] noexcept {
        for (std::uint32_t round = 0; round < kRounds; ++round) {
            take_and_give_spans();
            take_and_give_blocks();
        }
    };
    ::fixy::thread::run_joined_raw_probe(
        ::fixy::BgLoadCtx{eff::testing::bg()}, kTest, "the threads share the count of the process on purpose",
        ::fixy::thread::ThreadOptions{}, [work] noexcept { work(); }, [work] noexcept { work(); },
        [work] noexcept { work(); }, [work] noexcept { work(); })
        .expect("the host starts the four threads of the case");
}

// The threads of the second turn take the chunks and the spans whose pages the first purge returned.
void threads_leave_no_rest() noexcept {
    purge_each_free_page();
    std::size_t const before = held_bytes();
    for (std::uint32_t turn = 0; turn < 2; ++turn) {
        run_four_threads();
        CRUCIBLE_TEST_ASSERT(kTest, held_bytes() > before);
        purge_each_free_page();
        CRUCIBLE_TEST_ASSERT(kTest, held_bytes() == before);
    }
    pass(kTest, "  threads_leave_no_rest: PASSED\n");
}

}  // namespace

int main() {
    span_counts_from_its_take_to_the_purge();
    span_past_the_largest_class_does_not_count();
    threads_leave_no_rest();
    pass(kTest, "test_alloc_held_memory: PASSED\n");
    return 0;
}
