// The visits of the purger to the heaps whose thread sleeps (the visits of
// foundation/alloc/HeapState.h), with the steps of the purger of the process and with no clock.
// test_alloc_rest_stress.cpp runs work with drawn sizes beside a purger with no pause.
//
//   - The program has no memory helper, so its first thread registers no barrier of the process.  The child hook of a
//     helper would end the shortage of each child in a build with ThreadSanitizer.
//   - While memory is free, no visit offers a page.  The visits start at the next flip after memory got scarce.
//   - A small shortage takes pages of the thread that slept longest, and it leaves the other ones alone.
//   - A thread that wakes in the middle of the visits of its heap does not go on with their step.
//   - Flips of the sources alone bring no visit, because an awake thread hears of none of them.
//   - The news of a period with no flip takes no page from a thread, and it tells the purger who sleeps.
//   - A visit starts no step of the thread and hides none.  After its wake, a thread gives its noted pages back when a
//     flip asked it, and else it keeps them.
//   - An offer before a hit of a limit takes pages of the upper half of a heap at rest alone, one time in a rest.  A
//     shortage then still gets each free page of the heap, also when the offer stopped in the middle of the half.
//   - After a rest of 2^30 flips, a heap gets no visit for one flip, because its thread would pass the gate.
//   - A thread frees most of its blocks and takes no slow path after that.  After some flips, the kernel can
//     take each page but the ones of its live blocks and of the blocks in its bin.  Each page keeps its frame
//     until then.  The thread takes its blocks again, at the same addresses as with no flip in between, and
//     each live block keeps its bytes.
//   - A zeroed take gives zeros on an offered page, whether the kernel took it or not.
//   - A host that refuses an offer keeps each page, and no visit gives a frame back in its place.
//   - A child of a fork and its parent write into the offered pages of their heaps, and each one reads its own
//     bytes.
//   - The page of a freed block that holds the link of a list of its owner takes no offer.
//   - A chunk whose pages were offered goes back whole when its last block goes, with no shortage.
//   - The heap of an ended thread offers its free pages too.
//   - A thread that ends after its rest, or that empties its bins, starts the steps of the purger again.  So
//     the kernel can take the pages of these blocks too.
//   - A host that refuses the barrier of the process has no visit: each page keeps its frame, and
//     the thread goes on as before.  A filter of the system calls that comes after the first visit does the
//     same to the later ones.
//   - Threads that stay in a slow path hold no flip, and the purger still visits the heap behind them.
//   - Heaps at rest whose boxes wait in a chain that nobody serves hold no flip, also when there are more of
//     them than the visits with pages of one step.
//   - A child of a fork whose heap was in a visit of its parent goes on with that heap.
//   - Threads that wake, go on and end while the purger steps with no pause keep their bytes.  The
//     tsan preset runs it with no suppression.

#include <foundation/AlignedBytes.h>
#include <foundation/alloc/ChunkMap.h>
#include <foundation/alloc/HeapState.h>
#include <foundation/alloc/Layout.h>
#include <foundation/alloc/Outbox.h>
#include <foundation/alloc/Purge.h>
#include <foundation/alloc/Root.h>
#include <foundation/alloc/RunBox.h>
#include <foundation/heap/RawHeap.h>
#include <foundation/heap/RootTesting.h>

#include <fixy/Core.h>
#include <fixy/Ctx.h>
#include <fixy/check/Check.h>
#include <fixy/os/ChunkSourceTesting.h>
#include <fixy/os/Process.h>
#include <fixy/os/ThreadTasks.h>
#include <foundation/core/Report.h>
#include <foundation/effects/Effect.h>
#include <foundation/os/Errno.h>
#include <foundation/os/ProcessBarrier.h>

#include "../filtered_call.h"
#include "rest_work.h"

#include <cstddef>
#include <cstdint>
#include <utility>

namespace {

namespace alloc = ::foundation::alloc;
namespace core = ::foundation::core;
namespace os = ::foundation::os;

using ::crucible::test::Blocks;
using ::crucible::test::count_frames;
using ::crucible::test::count_frames_in_a_shortage;
using ::crucible::test::fits_to_offers;
using ::crucible::test::flip;
using ::crucible::test::heap_of_thread;
using ::crucible::test::kBlocks;
using ::crucible::test::kFlips;
using ::crucible::test::kLiveBlocks;
using ::crucible::test::make_memory_scarce;
using ::crucible::test::most_kept_pages;
using ::crucible::test::Offsets;
using ::crucible::test::test_ctx;
using ::crucible::test::visit_for_a_rest;
using ::crucible::test::visit_up_to_the_flip;
using ::crucible::test::Work;
using ::fixy::TestRunnerCtx;
using ::fixy::check::pass;
using ::foundation::heap::RawHeap;
using ::foundation::heap::RootTesting;

// The turns of a thread that sleeps and of the test, which one word tells.
enum class Turn : std::uint32_t {
    works,
    sleeps,
    wakes,
    sleeps_again,
    ends,
};

void wait_for(core::Atomic<Turn> const& turn, Turn wanted) noexcept {
    while (turn.load_acquire() != wanted)
        CRUCIBLE_SPIN_PAUSE;
}
void wait_for_count(core::Atomic<std::uint32_t> const& count, std::uint32_t wanted) noexcept {
    while (count.load_acquire() < wanted)
        CRUCIBLE_SPIN_PAUSE;
}

// A word that tells the order and the places of all blocks.
[[nodiscard]] std::uint64_t fold_places(Blocks const& blocks) noexcept {
    std::uint64_t word = 0;
    for (core::Index<kBlocks> const index : core::IndexRange<kBlocks>{})
        word = core::wrapping_mul(word, std::uint64_t{0x100000001B3}) ^ ::crucible::test::offset_of(blocks.at(index));
    return word;
}

// The frames at the sleep of the thread and after the flips, and the pages that the visits offered.
struct SleepFrames final {
    std::size_t before = 0;
    std::size_t after = 0;
    std::size_t offered = 0;
};

// The memory of the host after the flips of a rest.
enum class HostMemory : std::uint8_t {
    // The host decides: an offered page keeps its old bytes on a host with free memory.
    as_it_is,
    // The kernel takes each one.
    short_of_pages,
};

// A thread frees most of its blocks, sleeps for so many flips, and takes them again.  Prints the places of the
// blocks, which the caller compares.
[[nodiscard]] SleepFrames sleep_for_flips(TestRunnerCtx const& test, std::uint32_t flips, HostMemory memory) noexcept {
    core::Atomic<Turn> turn{Turn::works};
    Offsets offsets{};
    SleepFrames frames{};
    ::fixy::BgLoadCtx const bg{::foundation::effects::testing::bg()};
    auto const joined = ::fixy::thread::run_beside(
        bg, ::fixy::thread::ThreadOptions{},
        [&turn, &offsets]() noexcept {
            Blocks blocks{};
            Work work{heap_of_thread()};
            work.fill(blocks);
            work.free_most(blocks);
            offsets.publish(blocks);
            turn.store_release(Turn::sleeps);
            wait_for(turn, Turn::wakes);
            work.refill(blocks);
            core::report(core::Sink::Out, "places {}\n", fold_places(blocks));
            work.free_each(blocks);
        },
        [&test, &turn, &offsets, &frames, flips, memory]() noexcept {
            wait_for(turn, Turn::sleeps);
            frames.before = count_frames(offsets);
            for (std::uint32_t count = 0; count < flips; ++count)
                frames.offered += visit_up_to_the_flip(test);
            frames.after = memory == HostMemory::as_it_is ? count_frames(offsets) : count_frames_in_a_shortage(offsets);
            turn.store_release(Turn::wakes);
        });
    CRUCIBLE_TEST_ASSERT(test, joined.is_ok());
    return frames;
}

// The pages that the visits of a whole rest offer: each one with no live block, and with no block of the bin of the
// thread while the bin is full.  The scattered order of the releases puts each block of the bin on a page of its own.
constexpr std::size_t kOffersWithEmptyBins = kBlocks / 4 - kLiveBlocks;
[[nodiscard]] std::size_t offers_with_a_full_bin() noexcept { return kBlocks / 4 - most_kept_pages(); }

// Runs the body in a child process, which can read its page map, and gives the output of the child.
template <class Body>
[[nodiscard]] ::fixy::process::ChildReport run_in_child(TestRunnerCtx const& test, Body const& body) noexcept {
    auto const run = [&test, &body](::fixy::process::ForkedChild const& forked) noexcept {
        ::fixy::process::permit_own_page_map(test, forked);
        ::foundation::linear::call_lent(body);
    };
    ::fixy::process::ChildReport report =
        ::fixy::process::wait(::fixy::process::spawn_child(test, run).expect("the test starts a child"))
            .expect("the test waits for its child");
    if (!report.is_exit_with(0)) core::report(core::Sink::Err, "{}\n", report.output());
    CRUCIBLE_TEST_ASSERT(test, report.is_exit_with(0));
    return report;
}

// A program of the layer foundation links fixy with no start step of the memory helper, and the thread door brings none.
void first_thread_with_no_helper_registers_no_barrier(TestRunnerCtx const& test) {
    static_cast<void>(run_in_child(test, []() noexcept {
        ::fixy::BgLoadCtx const bg{::foundation::effects::testing::bg()};
        auto const joined =
            ::fixy::thread::run_beside(bg, ::fixy::thread::ThreadOptions{}, []() noexcept {}, []() noexcept {});
        CRUCIBLE_TEST_ASSERT(test_ctx(), joined.is_ok() && !os::has_process_barrier());
    }));
    pass(test, "  first_thread_with_no_helper_registers_no_barrier: PASSED\n");
}

// The places of the blocks are the same in each case, so neither a visit nor the kernel changes an address.
void sleeping_thread_offers_its_free_pages(TestRunnerCtx const& test) {
    ::fixy::process::ChildReport const taken = run_in_child(test, []() noexcept {
        TestRunnerCtx const inner = test_ctx();
        SleepFrames const frames = sleep_for_flips(inner, kFlips, HostMemory::short_of_pages);
        CRUCIBLE_TEST_ASSERT(inner, frames.before == kBlocks / 4);
        // The purge counts these pages, so the memory helper knows that its period had work.
        CRUCIBLE_TEST_ASSERT(inner, frames.offered == offers_with_a_full_bin());
        CRUCIBLE_TEST_ASSERT(inner, fits_to_offers(frames.after, frames.offered));
    });
    // A host with free memory takes no page here, but another program can press on the memory of this one.
    ::fixy::process::ChildReport const as_it_is = run_in_child(test, []() noexcept {
        TestRunnerCtx const inner = test_ctx();
        SleepFrames const frames = sleep_for_flips(inner, kFlips, HostMemory::as_it_is);
        CRUCIBLE_TEST_ASSERT(inner, frames.before == kBlocks / 4);
        CRUCIBLE_TEST_ASSERT(inner, frames.offered == offers_with_a_full_bin());
        CRUCIBLE_TEST_ASSERT(inner, frames.after <= frames.before && frames.after >= frames.before - frames.offered);
    });
    // Without a flip, no page is an offered one, so a shortage takes none.
    ::fixy::process::ChildReport const alone = run_in_child(test, []() noexcept {
        TestRunnerCtx const inner = test_ctx();
        SleepFrames const frames = sleep_for_flips(inner, 0, HostMemory::short_of_pages);
        CRUCIBLE_TEST_ASSERT(inner, frames.before == kBlocks / 4 && frames.after == frames.before);
        CRUCIBLE_TEST_ASSERT(inner, frames.offered == 0);
    });
    CRUCIBLE_TEST_ASSERT(test, taken.output() == alone.output() && as_it_is.output() == alone.output());
    pass(test, "  sleeping_thread_offers_its_free_pages: PASSED\n");
}

// While memory is free, no visit offers a page, so a shortage of the test takes none.  When memory gets scarce in the
// middle of the same rest, the next flip offers the pages of each heap that slept all that time.
void free_memory_brings_no_visit(TestRunnerCtx const& test) {
    static_cast<void>(run_in_child(test, []() noexcept {
        TestRunnerCtx const inner = test_ctx();
        SleepFrames const frames = sleep_for_flips(inner, kFlips, HostMemory::short_of_pages);
        CRUCIBLE_TEST_ASSERT(inner, frames.before == kBlocks / 4 && frames.after == frames.before);
        CRUCIBLE_TEST_ASSERT(inner, frames.offered == 0);
    }));
    static_cast<void>(run_in_child(test, []() noexcept {
        TestRunnerCtx const inner = test_ctx();
        Offsets offsets{};
        ::fixy::BgLoadCtx const bg{::foundation::effects::testing::bg()};
        auto const joined = ::fixy::thread::run_joined(bg, ::fixy::thread::ThreadOptions{}, [&offsets]() noexcept {
            Blocks blocks{};
            Work work{heap_of_thread()};
            work.fill(blocks);
            work.free_most(blocks);
            offsets.publish(blocks);
            return std::uint32_t{0};
        });
        CRUCIBLE_TEST_ASSERT(inner, joined.is_ok());
        std::size_t offered = 0;
        for (std::uint32_t count = 0; count < 2 * kFlips; ++count)
            offered += visit_up_to_the_flip(inner);
        CRUCIBLE_TEST_ASSERT(inner, offered == 0);
        make_memory_scarce();
        CRUCIBLE_TEST_ASSERT(inner, visit_up_to_the_flip(inner) >= kBlocks / 4 - most_kept_pages());
    }));
    pass(test, "  free_memory_brings_no_visit: PASSED\n");
}

// Two threads sleep, and the first one sleeps longer.  A shortage of one page takes pages of that one alone, at most
// those of one chunk, and then the visits end, also with more flips and after the next look.  They start again when the
// kernel took these pages.
void small_shortage_takes_only_the_longest_rest(TestRunnerCtx const& test) {
    static_cast<void>(run_in_child(test, []() noexcept {
        core::Atomic<std::uint32_t> asleep{0};
        core::Atomic<std::uint32_t> is_over{0};
        core::Atomic<std::uint32_t> can_start{0};
        Offsets longest{};
        Offsets later{};
        auto const make_sleeper = [&asleep, &is_over, &can_start](Offsets& places, std::uint32_t number) noexcept {
            return [&asleep, &is_over, &can_start, &places, number]() noexcept {
                while (can_start.load_acquire() < number)
                    CRUCIBLE_SPIN_PAUSE;
                Blocks blocks{};
                Work work{heap_of_thread()};
                work.fill(blocks);
                work.free_most(blocks);
                places.publish(blocks);
                asleep.store_release(number + 1);
                while (is_over.load_acquire() == 0)
                    CRUCIBLE_SPIN_PAUSE;
                return std::uint32_t{0};
            };
        };
        ::fixy::BgLoadCtx const bg{::foundation::effects::testing::bg()};
        auto const joined = ::fixy::thread::run_joined(
            bg, ::fixy::thread::ThreadOptions{}, make_sleeper(longest, 0), make_sleeper(later, 1),
            [&asleep, &is_over, &can_start, &longest, &later]() noexcept {
                TestRunnerCtx const inner = test_ctx();
                while (asleep.load_acquire() < 1)
                    CRUCIBLE_SPIN_PAUSE;
                flip(inner);
                can_start.store_release(1);
                while (asleep.load_acquire() < 2)
                    CRUCIBLE_SPIN_PAUSE;
                for (std::uint32_t count = 0; count < alloc::kFlipsToRest; ++count)
                    flip(inner);
                make_memory_scarce(1);
                std::size_t const offered = visit_up_to_the_flip(inner);
                CRUCIBLE_TEST_ASSERT(inner, offered >= 1 && offered <= alloc::kPagesPerChunk);
                CRUCIBLE_TEST_ASSERT(inner, visit_up_to_the_flip(inner) == 0);
                // The next look finds the same shortage, and the heap still gives its pages.
                make_memory_scarce(1);
                CRUCIBLE_TEST_ASSERT(inner, visit_up_to_the_flip(inner) == 0);
                CRUCIBLE_TEST_ASSERT(inner, fits_to_offers(count_frames_in_a_shortage(longest), offered));
                CRUCIBLE_TEST_ASSERT(inner, count_frames_in_a_shortage(later) == kBlocks / 4);
                // The kernel took the pages, so its count is zero, and the purger has to offer other ones.
                make_memory_scarce(1, 0);
                CRUCIBLE_TEST_ASSERT(inner, visit_up_to_the_flip(inner) >= 1);
                is_over.store_release(1);
                return std::uint32_t{0};
            });
        CRUCIBLE_TEST_ASSERT(test_ctx(), joined.is_ok());
    }));
    pass(test, "  small_shortage_takes_only_the_longest_rest: PASSED\n");
}

// Takes blocks of 64 bytes and gives them back, some times.  Each round runs many slow paths of the heap, and no block
// lies on a page of the blocks of the test.
void run_slow_paths(alloc::HeapState& heap) noexcept {
    alloc::SizeClass const small =
        alloc::class_of_rounded_bytes(core::ByteCount{std::size_t{64}}).expect("64 bytes have a class");
    Blocks blocks{};
    for (std::uint32_t round = 0; round < 8; ++round) {
        for (core::Index<kBlocks> const index : core::IndexRange<kBlocks>{})
            blocks.set(index, RawHeap::allocate(::foundation::effects::testing::test(), heap, small));
        for (core::Index<kBlocks> const index : core::IndexRange<kBlocks>{})
            RawHeap::release(::foundation::effects::testing::test(), heap, small, blocks.at(index));
    }
}

// A shortage of one page stops the visits in the middle of a heap.  Then the thread wakes and runs many slow paths with
// no flip.  It leaves the step of the visits alone, so it gives no page back itself, and a shortage takes the offered
// pages and no other one.
void waking_thread_leaves_the_step_of_the_visits(TestRunnerCtx const& test) {
    static_cast<void>(run_in_child(test, []() noexcept {
        TestRunnerCtx const inner = test_ctx();
        core::Atomic<Turn> turn{Turn::works};
        Offsets offsets{};
        ::fixy::BgLoadCtx const bg{::foundation::effects::testing::bg()};
        auto const joined = ::fixy::thread::run_beside(
            bg, ::fixy::thread::ThreadOptions{},
            [&turn, &offsets]() noexcept {
                Blocks blocks{};
                alloc::HeapState& heap = heap_of_thread();
                Work work{heap};
                work.fill(blocks);
                work.free_most(blocks);
                offsets.publish(blocks);
                turn.store_release(Turn::sleeps);
                wait_for(turn, Turn::wakes);
                run_slow_paths(heap);
                turn.store_release(Turn::sleeps);
                wait_for(turn, Turn::ends);
            },
            [&inner, &turn, &offsets]() noexcept {
                wait_for(turn, Turn::sleeps);
                for (std::uint32_t count = 0; count < alloc::kFlipsToRest; ++count)
                    flip(inner);
                make_memory_scarce(1);
                std::size_t const offered = visit_up_to_the_flip(inner);
                CRUCIBLE_TEST_ASSERT(inner, offered >= 1 && offered <= alloc::kPagesPerChunk);
                turn.store_release(Turn::wakes);
                wait_for(turn, Turn::sleeps);
                CRUCIBLE_TEST_ASSERT(inner, fits_to_offers(count_frames_in_a_shortage(offsets), offered));
                turn.store_release(Turn::ends);
            });
        CRUCIBLE_TEST_ASSERT(inner, joined.is_ok());
    }));
    pass(test, "  waking_thread_leaves_the_step_of_the_visits: PASSED\n");
}

// A thread runs slow paths and hears of no flip, because each flip is one of the sources alone.  So it reads no gate, and
// a visit could meet it in the middle of a change.  The purger counts no such flip for a rest.  After enough flips with
// news and no slow path, it visits the heap, also in a step whose own flip has no news.
void quiet_flips_bring_no_visit(TestRunnerCtx const& test) {
    static_cast<void>(run_in_child(test, []() noexcept {
        TestRunnerCtx const inner = test_ctx();
        make_memory_scarce();
        alloc::HeapState& heap = heap_of_thread();
        Blocks blocks{};
        Work work{heap};
        work.fill(blocks);
        work.free_most(blocks);
        std::size_t offered = 0;
        for (std::uint32_t count = 0; count < 2 * kFlips; ++count) {
            run_slow_paths(heap);
            offered += visit_up_to_the_flip(inner, alloc::FlipNews::sources_only);
        }
        CRUCIBLE_TEST_ASSERT(inner, offered == 0);
        for (std::uint32_t count = 0; count < alloc::kFlipsToRest; ++count)
            offered += visit_up_to_the_flip(inner);
        CRUCIBLE_TEST_ASSERT(inner, offered == 0);
        offered = visit_up_to_the_flip(inner, alloc::FlipNews::sources_only);
        CRUCIBLE_TEST_ASSERT(inner, offered >= kBlocks / 4 - most_kept_pages());
    }));
    pass(test, "  quiet_flips_bring_no_visit: PASSED\n");
}

// The news of a period asks a thread for nothing, so each of its pages keeps its frame, also after many of them.  But it
// tells who sleeps: an awake thread gets no visit, and after some periods with no slow path, the first step of a shortage
// visits the heap.
void periods_tell_who_sleeps(TestRunnerCtx const& test) {
    static_cast<void>(run_in_child(test, []() noexcept {
        TestRunnerCtx const inner = test_ctx();
        alloc::process_shortage.note_look(0, 0);
        alloc::HeapState& heap = heap_of_thread();
        Blocks blocks{};
        Work work{heap};
        work.fill(blocks);
        Offsets offsets{};
        offsets.publish(blocks);
        work.free_most(blocks);
        for (std::uint32_t count = 0; count < 2 * kFlips; ++count) {
            ::crucible::test::tell_period(inner);
            run_slow_paths(heap);
        }
        CRUCIBLE_TEST_ASSERT(inner, count_frames(offsets) == kBlocks / 4);
        make_memory_scarce();
        CRUCIBLE_TEST_ASSERT(inner, visit_up_to_the_flip(inner, alloc::FlipNews::sources_only) == 0);
        for (std::uint32_t count = 0; count < alloc::kFlipsToRest; ++count)
            ::crucible::test::tell_period(inner);
        std::size_t const offered = visit_up_to_the_flip(inner, alloc::FlipNews::sources_only);
        CRUCIBLE_TEST_ASSERT(inner, offered >= kBlocks / 4 - most_kept_pages());
    }));
    pass(test, "  periods_tell_who_sleeps: PASSED\n");
}

// A flip asks a thread, and its own step notes each free page, which is due at the next such flip.  Then only periods
// pass, and the thread rests.  A shortage of one page brings a visit that stops in the middle of the heap.  After it,
// so many flips ask the thread before it wakes.  With none, the thread gives no page back, and each page without an
// offer keeps its frame.  With as many as the periods before the visit, it gives the noted pages back.
void run_wake_after_a_visit(std::uint32_t asked_flips) noexcept {
    TestRunnerCtx const inner = test_ctx();
    alloc::process_shortage.note_look(0, 0);
    alloc::HeapState& heap = heap_of_thread();
    Blocks blocks{};
    Work work{heap};
    work.fill(blocks);
    Offsets offsets{};
    offsets.publish(blocks);
    work.free_most(blocks);
    flip(inner);
    run_slow_paths(heap);
    CRUCIBLE_TEST_ASSERT(inner, count_frames(offsets) == kBlocks / 4);
    for (std::uint32_t count = 0; count < alloc::kFlipsToRest; ++count)
        ::crucible::test::tell_period(inner);
    make_memory_scarce(1);
    std::size_t const offered = visit_up_to_the_flip(inner, alloc::FlipNews::sources_only);
    CRUCIBLE_TEST_ASSERT(inner, offered >= 1 && offered <= alloc::kPagesPerChunk);
    alloc::process_shortage.note_look(0, 0);
    for (std::uint32_t count = 0; count < asked_flips; ++count)
        flip(inner);
    run_slow_paths(heap);
    // The kernel takes the offered pages first, so they do not hide another page that lost its frame.  A page that the
    // thread gave back has no frame on each host.
    std::size_t const given_back = asked_flips == 0 ? 0 : offers_with_a_full_bin() - offered;
    CRUCIBLE_TEST_ASSERT(inner, fits_to_offers(count_frames_in_a_shortage(offsets) + given_back, offered));
}

void visit_leaves_the_step_of_the_thread(TestRunnerCtx const& test) {
    static_cast<void>(run_in_child(test, []() noexcept { run_wake_after_a_visit(0); }));
    static_cast<void>(run_in_child(test, []() noexcept { run_wake_after_a_visit(alloc::kFlipsToRest); }));
    pass(test, "  visit_leaves_the_step_of_the_thread: PASSED\n");
}

// How many pages an offer before a hit wants.
enum class ReadyPages : std::uint8_t {
    // More than the heap has.
    each_one,
    // One, so the offer stops behind the first call.
    one,
};

// A thread rests for two periods.  The pages of its lowest chunk, which its next takes need first, keep their frames in
// a shortage of the host after the offer.  Then the memory of the process runs out, and the kernel gets the other free
// pages too.  The thread takes its blocks again, and each live block has its bytes.
void run_ready_offer(ReadyPages wanted) noexcept {
    TestRunnerCtx const inner = test_ctx();
    alloc::process_shortage.note_look(0, 0);
    Blocks blocks{};
    Work work{heap_of_thread()};
    work.fill(blocks);
    Offsets offsets{};
    offsets.publish(blocks);
    work.free_most(blocks);
    constexpr std::size_t kUsed = kBlocks / 4;
    CRUCIBLE_TEST_ASSERT(inner, ::crucible::test::offer_ready(inner, kUsed) == 0);
    for (std::uint32_t count = 0; count < alloc::kFlipsToRest; ++count)
        ::crucible::test::tell_period(inner);
    std::size_t const offered = ::crucible::test::offer_ready(inner, wanted == ReadyPages::one ? 1 : kBlocks);
    CRUCIBLE_TEST_ASSERT(inner, offered != 0 && offered <= kUsed / 2);
    if (wanted == ReadyPages::each_one) {
        // The heap gave its half, so neither the next call nor the next period gets a page.
        CRUCIBLE_TEST_ASSERT(inner, ::crucible::test::offer_ready(inner, kBlocks) == 0);
        ::crucible::test::tell_period(inner);
        CRUCIBLE_TEST_ASSERT(inner, ::crucible::test::offer_ready(inner, kBlocks) == 0);
    }
    CRUCIBLE_TEST_ASSERT(inner, fits_to_offers(count_frames_in_a_shortage(offsets), offered));
    std::uint64_t const lowest_chunk = ::crucible::test::first_chunk_of(offsets);
    ChunkFrames const lowest{lowest_chunk};
    for (core::Index<kBlocks> const index : core::IndexRange<kBlocks>{}) {
        std::uint64_t const offset = offsets.at(index);
        if (offset >> alloc::kChunkShift != lowest_chunk) continue;
        CRUCIBLE_TEST_ASSERT(inner, lowest.has_frame(alloc::ChunkPageIndex::mask(offset >> alloc::kPageShift)));
    }
    make_memory_scarce();
    std::size_t const offered_later = visit_for_a_rest(inner);
    CRUCIBLE_TEST_ASSERT(inner, offered + offered_later == offers_with_a_full_bin());
    CRUCIBLE_TEST_ASSERT(inner, fits_to_offers(count_frames_in_a_shortage(offsets), offered + offered_later));
    work.refill(blocks);
    work.free_each(blocks);
}

void ready_pages_come_from_the_upper_half(TestRunnerCtx const& test) {
    static_cast<void>(run_in_child(test, []() noexcept { run_ready_offer(ReadyPages::each_one); }));
    static_cast<void>(run_in_child(test, []() noexcept { run_ready_offer(ReadyPages::one); }));
    pass(test, "  ready_pages_come_from_the_upper_half: PASSED\n");
}

// A rest of 2^30 flips with news.  The word of the look is the same again, so a slow path of the thread would pass a closed
// gate.  The purger leaves the heap alone for that flip, and it visits the heap after the next one.
void rest_of_a_whole_turn_brings_no_visit(TestRunnerCtx const& test) {
    static_cast<void>(run_in_child(test, []() noexcept {
        TestRunnerCtx const inner = test_ctx();
        make_memory_scarce();
        alloc::HeapState& heap = heap_of_thread();
        Blocks blocks{};
        Work work{heap};
        work.fill(blocks);
        work.free_most(blocks);
        flip(inner);
        // The thread hears of the flip here, and then it rests.
        run_slow_paths(heap);
        RootTesting::with_host_source(inner.cap(), [&inner](alloc::ChunkSource& source) noexcept {
            ::fixy::pages::pass_told_turn(inner, source);
        });
        CRUCIBLE_TEST_ASSERT(inner, visit_up_to_the_flip(inner) == 0);
        CRUCIBLE_TEST_ASSERT(inner, visit_up_to_the_flip(inner) >= kBlocks / 4 - most_kept_pages());
    }));
    pass(test, "  rest_of_a_whole_turn_brings_no_visit: PASSED\n");
}

// The slots that a zeroed take of a test takes from the heap of its thread.  In a build with AddressSanitizer or
// ThreadSanitizer, the allocator of the sanitizer gives the blocks of an owner, so the heap gives none.
#if defined(__SANITIZE_ADDRESS__) || defined(__SANITIZE_THREAD__)
constexpr std::size_t kSlotsOfZeroedTake = 0;
#else
constexpr std::size_t kSlotsOfZeroedTake = 1;
#endif

// A zeroed take after the offers: a page holds its old bytes, or zeros when the kernel took it, and each byte of the
// block reads zero in both cases.  Only a build with no sanitizer takes these blocks on offered pages.
void run_zeroed_takes(HostMemory memory) noexcept {
    TestRunnerCtx const inner = test_ctx();
    core::Atomic<Turn> turn{Turn::works};
    Offsets offsets{};
    ::fixy::BgLoadCtx const bg{::foundation::effects::testing::bg()};
    auto const joined = ::fixy::thread::run_beside(
        bg, ::fixy::thread::ThreadOptions{},
        [&turn, &offsets]() noexcept {
            Blocks blocks{};
            alloc::HeapState& heap = heap_of_thread();
            Work work{heap};
            work.fill(blocks);
            work.free_most(blocks);
            offsets.publish(blocks);
            turn.store_release(Turn::sleeps);
            wait_for(turn, Turn::wakes);
            {
                std::size_t const taken_before = heap.census().taken_slots().raw();
                std::size_t const most_binned = alloc::bin_capacity(::crucible::test::class_of_test());
                // The blocks live together, so each take gets a different one.
                core::FixedList<::foundation::AlignedBytes<64>, kBlocks / 2> zeroed{};
                while (zeroed.size() < kBlocks / 2) {
                    ::foundation::AlignedBytes<64> block = ::foundation::mint_aligned_bytes_zeroed(
                        ::foundation::effects::testing::test().alloc, alloc::BlockBytes<64>::constant<1024>());
                    for (std::uint8_t const byte : block.view())
                        CRUCIBLE_TEST_ASSERT(test_ctx(), byte == 0);
                    static_cast<void>(zeroed.append(std::move(block)).expect("the list has room for each block"));
                }
                CRUCIBLE_TEST_ASSERT(test_ctx(), heap.census().taken_slots().raw() + most_binned
                                                     >= taken_before + kSlotsOfZeroedTake * zeroed.size());
            }
            work.refill(blocks);
            work.free_each(blocks);
        },
        [&inner, &turn, &offsets, memory]() noexcept {
            wait_for(turn, Turn::sleeps);
            std::size_t const offered = visit_for_a_rest(inner);
            CRUCIBLE_TEST_ASSERT(inner, offered == offers_with_a_full_bin());
            if (memory == HostMemory::short_of_pages)
                CRUCIBLE_TEST_ASSERT(inner, fits_to_offers(count_frames_in_a_shortage(offsets), offered));
            turn.store_release(Turn::wakes);
        });
    CRUCIBLE_TEST_ASSERT(inner, joined.is_ok());
}

void zeroed_takes_on_offered_pages_read_zero(TestRunnerCtx const& test) {
    static_cast<void>(run_in_child(test, []() noexcept { run_zeroed_takes(HostMemory::as_it_is); }));
    static_cast<void>(run_in_child(test, []() noexcept { run_zeroed_takes(HostMemory::short_of_pages); }));
    pass(test, "  zeroed_takes_on_offered_pages_read_zero: PASSED\n");
}

// A kernel before Linux 4.5 has no such offer.  Then the pages keep their frames, and no visit gives one back.
void refused_offer_leaves_each_page(TestRunnerCtx const& test) {
    static_cast<void>(run_in_child(test, []() noexcept {
        TestRunnerCtx const inner = test_ctx();
        bool const is_filtered =
            ::crucible::test::filter_call({.call = ::crucible::test::FilteredSyscall::process_madvise,
                                           .mask = 0,
                                           .error = core::some(os::Errno{os::Errno::einval})})
            && ::crucible::test::filter_call({.call = ::crucible::test::FilteredSyscall::madvise,
                                              .argument = ::crucible::test::CallArgument::third,
                                              .value = os::kAdviseFree,
                                              .error = core::some(os::Errno{os::Errno::einval})});
        if (!is_filtered) {
            core::report(core::Sink::Err, "[skipped] the host refuses a filter of the system calls of a thread\n");
            return;
        }
        SleepFrames const frames = sleep_for_flips(inner, kFlips, HostMemory::short_of_pages);
        CRUCIBLE_TEST_ASSERT(inner, frames.before == kBlocks / 4 && frames.after == frames.before);
        CRUCIBLE_TEST_ASSERT(inner, frames.offered == 0);
    }));
    pass(test, "  refused_offer_leaves_each_page: PASSED\n");
}

// A fork while pages are offered ones.  The child writes into each block of its heap, and the parent does the same
// after it.  Both read their own bytes.
void run_fork_beside_offers(HostMemory memory) noexcept {
    TestRunnerCtx const inner = test_ctx();
    Work work{heap_of_thread()};
    Blocks blocks{};
    work.fill(blocks);
    work.free_most(blocks);
    Offsets offsets{};
    offsets.publish(blocks);
    // The calling thread is the purger here, and it takes no slow path of its heap in the flips.
    std::size_t const offered = visit_for_a_rest(inner);
    CRUCIBLE_TEST_ASSERT(inner, offered == offers_with_a_full_bin());
    if (memory == HostMemory::short_of_pages)
        CRUCIBLE_TEST_ASSERT(inner, fits_to_offers(count_frames_in_a_shortage(offsets), offered));
    static_cast<void>(run_in_child(inner, [&work, &blocks]() noexcept {
        work.refill(blocks);
        work.free_each(blocks);
    }));
    work.refill(blocks);
    work.free_each(blocks);
}

void fork_beside_offers_keeps_the_bytes(TestRunnerCtx const& test) {
    static_cast<void>(run_in_child(test, []() noexcept { run_fork_beside_offers(HostMemory::as_it_is); }));
    static_cast<void>(run_in_child(test, []() noexcept { run_fork_beside_offers(HostMemory::short_of_pages); }));
    pass(test, "  fork_beside_offers_keeps_the_bytes: PASSED\n");
}

// The end of a thread runs one slice, and the visits give the rest.  The live blocks belong to nobody then.
void heap_of_an_ended_thread_gives_its_free_pages_back(TestRunnerCtx const& test) {
    static_cast<void>(run_in_child(test, []() noexcept {
        TestRunnerCtx const inner = test_ctx();
        Offsets offsets{};
        ::fixy::BgLoadCtx const bg{::foundation::effects::testing::bg()};
        auto const joined = ::fixy::thread::run_joined(bg, ::fixy::thread::ThreadOptions{}, [&offsets]() noexcept {
            Blocks blocks{};
            Work work{heap_of_thread()};
            work.fill(blocks);
            work.free_most(blocks);
            offsets.publish(blocks);
            return std::uint32_t{0};
        });
        CRUCIBLE_TEST_ASSERT(inner, joined.is_ok());
        std::size_t const offered = visit_for_a_rest(inner);
        // The end of the thread emptied its bins.
        CRUCIBLE_TEST_ASSERT(inner, offered == kOffersWithEmptyBins);
        CRUCIBLE_TEST_ASSERT(inner, fits_to_offers(count_frames_in_a_shortage(offsets), offered));
    }));
    pass(test, "  heap_of_an_ended_thread_gives_its_free_pages_back: PASSED\n");
}

// The allocator writes one word into a freed block: the link of a block that came home with no envelope
// (foundation/alloc/ReturnedBlocks.h).  The slot of that block counts as taken until its owner reads the link, so no
// visit offers its page.  A page that the kernel took would give the link zero, which ends the list, and the owner would
// lose each later block of it.  The owner frees the blocks of each second page, so the visits look at each slab, and the
// other thread frees the blocks between them.
void links_of_returned_blocks_stay_in_a_shortage(TestRunnerCtx const& test) {
    static constexpr auto is_on_own_page = [](std::uint64_t offset) noexcept {
        return ((offset >> alloc::kPageShift) & 1) != 0;
    };
    static_cast<void>(run_in_child(test, []() noexcept {
        TestRunnerCtx const inner = test_ctx();
        core::Atomic<Turn> turn{Turn::works};
        Offsets offsets{};
        ::fixy::BgLoadCtx const bg{::foundation::effects::testing::bg()};
        auto const joined = ::fixy::thread::run_beside(
            bg, ::fixy::thread::ThreadOptions{},
            [&turn, &offsets]() noexcept {
                Blocks blocks{};
                alloc::HeapState& heap = heap_of_thread();
                Work work{heap};
                work.fill(blocks);
                offsets.publish(blocks);
                work.free_where(blocks, [&offsets](core::Index<kBlocks> index) noexcept {
                    return !Work::is_live(index) && is_on_own_page(offsets.at(index));
                });
                turn.store_release(Turn::sleeps);
                wait_for(turn, Turn::wakes);
                heap.flush_bins();
                alloc::HeapCensus const census = heap.census();
                CRUCIBLE_TEST_ASSERT(test_ctx(), census.taken_slots().raw() == kLiveBlocks);
                CRUCIBLE_TEST_ASSERT(test_ctx(), census.slabs_with_wrong_bitmap().raw() == 0);
                work.refill(blocks);
                work.free_each(blocks);
            },
            [&inner, &turn, &offsets]() noexcept {
                wait_for(turn, Turn::sleeps);
                static_cast<void>(heap_of_thread());
                auto const base = static_cast<std::uint64_t>(alloc::alloc_root_.window(alloc::kHostWindow).base());
                // With a full table, each block goes home with no envelope.
                std::uint32_t const claimed =
                    RootTesting::set_claimed_envelopes(::foundation::effects::testing::test(), alloc::kEnvelopeCount);
                for (core::Index<kBlocks> const index : core::IndexRange<kBlocks>{}) {
                    if (Work::is_live(index) || is_on_own_page(offsets.at(index))) continue;
                    RawHeap::release_any(::foundation::effects::testing::test(), alloc::current_heap(),
                                         ::crucible::test::class_of_test(),
                                         alloc::AddressWord{base + offsets.at(index)});
                }
                static_cast<void>(RootTesting::set_claimed_envelopes(::foundation::effects::testing::test(), claimed));
                std::size_t const offered = visit_for_a_rest(inner);
                // Half of the pages hold links, and the visits offer no page of them.
                constexpr std::size_t kLinkedPages = kBlocks / 8;
                CRUCIBLE_TEST_ASSERT(inner, offered >= kLinkedPages - most_kept_pages() && offered <= kLinkedPages);
                CRUCIBLE_TEST_ASSERT(inner, fits_to_offers(count_frames_in_a_shortage(offsets), offered));
                turn.store_release(Turn::wakes);
            });
        CRUCIBLE_TEST_ASSERT(inner, joined.is_ok());
    }));
    pass(test, "  links_of_returned_blocks_stay_in_a_shortage: PASSED\n");
}

// An offer is no return, so it takes no place of one.  The thread wakes, frees its last blocks and ends, and its chunks
// go to the purger empty.  Then each frame goes back with no shortage, also the one of a page that only an offer
// reached.
void chunk_with_offered_pages_goes_back_whole(TestRunnerCtx const& test) {
    static_cast<void>(run_in_child(test, []() noexcept {
        TestRunnerCtx const inner = test_ctx();
        core::Atomic<Turn> turn{Turn::works};
        Offsets offsets{};
        ::fixy::BgLoadCtx const bg{::foundation::effects::testing::bg()};
        auto const joined = ::fixy::thread::run_beside(
            bg, ::fixy::thread::ThreadOptions{},
            [&turn, &offsets]() noexcept {
                Blocks blocks{};
                Work work{heap_of_thread()};
                work.fill(blocks);
                work.free_most(blocks);
                offsets.publish(blocks);
                turn.store_release(Turn::sleeps);
                wait_for(turn, Turn::wakes);
                work.free_where(blocks, [](core::Index<kBlocks> index) noexcept { return Work::is_live(index); });
            },
            [&inner, &turn]() noexcept {
                wait_for(turn, Turn::sleeps);
                for (std::uint32_t count = 0; count < kFlips; ++count)
                    flip(inner);
                turn.store_release(Turn::wakes);
            });
        CRUCIBLE_TEST_ASSERT(inner, joined.is_ok());
        for (std::uint32_t count = 0; count < kFlips; ++count)
            flip(inner);
        CRUCIBLE_TEST_ASSERT(inner, count_frames(offsets) == 0);
    }));
    pass(test, "  chunk_with_offered_pages_goes_back_whole: PASSED\n");
}

// How the blocks of the bins go home after the steps of a rest.
enum class AfterRest : std::uint8_t {
    the_thread_ends,
    the_thread_empties_its_bins,
};

// The next rest offers the pages of the blocks from the bins and no other page, and then a shortage comes.
void require_offers_of_the_bins(TestRunnerCtx const& inner, Offsets const& offsets) noexcept {
    CRUCIBLE_TEST_ASSERT(inner, visit_for_a_rest(inner) == kOffersWithEmptyBins - offers_with_a_full_bin());
    CRUCIBLE_TEST_ASSERT(inner, fits_to_offers(count_frames_in_a_shortage(offsets), kOffersWithEmptyBins));
}

template <AfterRest Way>
void run_bins_after_a_rest() noexcept {
    TestRunnerCtx const inner = test_ctx();
    core::Atomic<Turn> turn{Turn::works};
    Offsets offsets{};
    ::fixy::BgLoadCtx const bg{::foundation::effects::testing::bg()};
    auto const joined = ::fixy::thread::run_beside(
        bg, ::fixy::thread::ThreadOptions{},
        [&turn, &offsets]() noexcept {
            Blocks blocks{};
            alloc::HeapState& heap = heap_of_thread();
            Work work{heap};
            work.fill(blocks);
            work.free_most(blocks);
            offsets.publish(blocks);
            turn.store_release(Turn::sleeps);
            wait_for(turn, Turn::wakes);
            if constexpr (Way == AfterRest::the_thread_empties_its_bins) {
                heap.flush_bins();
                turn.store_release(Turn::sleeps_again);
                wait_for(turn, Turn::ends);
            }
        },
        [&inner, &turn, &offsets]() noexcept {
            wait_for(turn, Turn::sleeps);
            // The blocks of the bin keep their pages out of these offers.  No shortage comes here: it would start to
            // write those pages to the swap, and the kernel passes over a page in such a write at the next offer.
            CRUCIBLE_TEST_ASSERT(inner, visit_for_a_rest(inner) == offers_with_a_full_bin());
            turn.store_release(Turn::wakes);
            if constexpr (Way == AfterRest::the_thread_empties_its_bins) {
                wait_for(turn, Turn::sleeps_again);
                require_offers_of_the_bins(inner, offsets);
                turn.store_release(Turn::ends);
            }
        });
    CRUCIBLE_TEST_ASSERT(inner, joined.is_ok());
    if constexpr (Way == AfterRest::the_thread_ends) require_offers_of_the_bins(inner, offsets);
}

void bins_that_go_home_after_a_rest_give_their_pages_back(TestRunnerCtx const& test) {
    static_cast<void>(run_in_child(test, &run_bins_after_a_rest<AfterRest::the_thread_ends>));
    static_cast<void>(run_in_child(test, &run_bins_after_a_rest<AfterRest::the_thread_empties_its_bins>));
    pass(test, "  bins_that_go_home_after_a_rest_give_their_pages_back: PASSED\n");
}

// Refuses the barrier of the process for the calling thread, or tells that the host takes no filter.
[[nodiscard]] bool refuse_the_barrier(os::Errno error) noexcept {
    bool const is_filtered = ::crucible::test::filter_call(
        {.call = ::crucible::test::FilteredSyscall::membarrier, .mask = 0, .error = core::some(os::Errno{error})});
    if (!is_filtered)
        core::report(core::Sink::Err, "[skipped] the host refuses a filter of the system calls of a thread\n");
    return is_filtered;
}

void refused_barrier_leaves_each_page(TestRunnerCtx const& test) {
    static_cast<void>(run_in_child(test, []() noexcept {
        TestRunnerCtx const inner = test_ctx();
        if (!refuse_the_barrier(os::Errno::enosys)) return;
        SleepFrames const frames = sleep_for_flips(inner, kFlips, HostMemory::short_of_pages);
        CRUCIBLE_TEST_ASSERT(inner, frames.before == kBlocks / 4 && frames.after == frames.before);
        CRUCIBLE_TEST_ASSERT(inner, frames.offered == 0);
    }));
    pass(test, "  refused_barrier_leaves_each_page: PASSED\n");
}

// The first rest has its visits, so the process registered for the barrier.  The filter comes after them.
void late_filter_ends_the_visits(TestRunnerCtx const& test) {
    static_cast<void>(run_in_child(test, []() noexcept {
        TestRunnerCtx const inner = test_ctx();
        core::Atomic<Turn> turn{Turn::works};
        Offsets offsets{};
        ::fixy::BgLoadCtx const bg{::foundation::effects::testing::bg()};
        auto const joined = ::fixy::thread::run_beside(
            bg, ::fixy::thread::ThreadOptions{},
            [&turn, &offsets]() noexcept {
                Blocks blocks{};
                Work work{heap_of_thread()};
                work.fill(blocks);
                work.free_most(blocks);
                offsets.publish(blocks);
                turn.store_release(Turn::sleeps);
                wait_for(turn, Turn::wakes);
                work.refill(blocks);
                work.free_most(blocks);
                offsets.publish(blocks);
                turn.store_release(Turn::sleeps_again);
                wait_for(turn, Turn::ends);
                work.refill(blocks);
                work.free_each(blocks);
            },
            [&inner, &turn, &offsets]() noexcept {
                wait_for(turn, Turn::sleeps);
                std::size_t const first_offered = visit_for_a_rest(inner);
                CRUCIBLE_TEST_ASSERT(inner, first_offered == offers_with_a_full_bin());
                CRUCIBLE_TEST_ASSERT(inner, fits_to_offers(count_frames_in_a_shortage(offsets), first_offered));
                bool const is_filtered = refuse_the_barrier(os::Errno::eperm);
                turn.store_release(Turn::wakes);
                wait_for(turn, Turn::sleeps_again);
                std::size_t const offered = visit_for_a_rest(inner);
                std::size_t const frames = count_frames_in_a_shortage(offsets);
                CRUCIBLE_TEST_ASSERT(inner, !is_filtered || (offered == 0 && frames == kBlocks / 4));
                turn.store_release(Turn::ends);
            });
        CRUCIBLE_TEST_ASSERT(inner, joined.is_ok());
    }));
    pass(test, "  late_filter_ends_the_visits: PASSED\n");
}

// The words between the threads of the next two cases and the test.
struct Company final {
    core::Atomic<std::uint32_t> ready{0};
    core::Atomic<std::uint32_t> closing{0};
    core::Atomic<std::uint32_t> closed{0};
    core::Atomic<std::uint32_t> is_over{0};
};

// A thread whose gate stays closed for the purger, as in a slow path that lost its CPU.
void stay_in_a_slow_path(Company& company) noexcept {
    // The heap at rest is claimed before this one, so the purger meets it behind the heaps of these threads.
    wait_for_count(company.ready, 1);
    alloc::HeapState& heap = heap_of_thread();
    RawHeap::release(
        ::foundation::effects::testing::test(), heap, ::crucible::test::class_of_test(),
        RawHeap::allocate(::foundation::effects::testing::test(), heap, ::crucible::test::class_of_test()));
    static_cast<void>(company.ready.fetch_add_acq_rel(1));
    wait_for_count(company.closing, 1);
    RawHeap::with_closed_gate(::foundation::effects::testing::test(), heap, [&company]() noexcept {
        static_cast<void>(company.closed.fetch_add_acq_rel(1));
        wait_for_count(company.is_over, 1);
    });
}

void threads_in_a_slow_path_hold_no_flip(TestRunnerCtx const& test) {
    // Enough threads to use each visit of a step.
    constexpr std::uint32_t kStuckThreads = 4;
    static_assert(kStuckThreads >= alloc::kVisitsOfStep);
    static_cast<void>(run_in_child(test, []() noexcept {
        TestRunnerCtx const inner = test_ctx();
        Company company{};
        Offsets offsets{};
        ::fixy::BgLoadCtx const bg{::foundation::effects::testing::bg()};
        // Each thread takes a body of its own.
        auto const make_thread = [&company]() noexcept {
            return [&company]() noexcept {
                stay_in_a_slow_path(company);
                return std::uint32_t{0};
            };
        };
        auto const joined = ::fixy::thread::run_joined(
            bg, ::fixy::thread::ThreadOptions{},
            [&company, &offsets]() noexcept {
                Blocks blocks{};
                Work work{heap_of_thread()};
                work.fill(blocks);
                work.free_most(blocks);
                offsets.publish(blocks);
                static_cast<void>(company.ready.fetch_add_acq_rel(1));
                wait_for_count(company.is_over, 1);
                return std::uint32_t{0};
            },
            make_thread(), make_thread(), make_thread(), make_thread(),
            [&company, &offsets]() noexcept {
                TestRunnerCtx const own = test_ctx();
                wait_for_count(company.ready, kStuckThreads + 1);
                std::size_t offered = 0;
                for (std::uint32_t count = 0; count < alloc::kFlipsToRest; ++count)
                    offered += visit_up_to_the_flip(own);
                company.closing.store_release(1);
                wait_for_count(company.closed, kStuckThreads);
                offered += visit_for_a_rest(own);
                CRUCIBLE_TEST_ASSERT(own, offered == offers_with_a_full_bin());
                CRUCIBLE_TEST_ASSERT(own, fits_to_offers(count_frames_in_a_shortage(offsets), offered));
                company.is_over.store_release(1);
                return std::uint32_t{0};
            });
        CRUCIBLE_TEST_ASSERT(inner, joined.is_ok());
    }));
    pass(test, "  threads_in_a_slow_path_hold_no_flip: PASSED\n");
}

// True when a box of the heap waits for a purger that serves the chain.
[[nodiscard]] bool has_waiting_box(alloc::HeapState& heap) noexcept {
    return RawHeap::with_run_boxes(::foundation::effects::testing::test(), heap, [](alloc::HeapBoxes& boxes) noexcept {
        alloc::RepairCount const now{alloc::alloc_root_.repairs()};
        bool is_waiting = false;
        for (alloc::BoxPlace const place : core::IndexRange<alloc::kBoxesOfHeap>{})
            is_waiting = is_waiting || (boxes.is_open_at(place) && boxes.at(place).state().waits_for_purger(now));
        return is_waiting;
    });
}

// Brings a box of the calling thread into the open chain.  A heap with few slow paths fills its boxes at the ends of
// its tasks, and the free chunks of four large blocks give it pages.
void offer_a_box(TestRunnerCtx const& inner, alloc::HeapState& heap) noexcept {
    constexpr alloc::SizeClass kWholeChunk = alloc::SizeClass::constant<alloc::kSizeClassCount>();
    auto const flip_and_end_a_task = [&inner]() noexcept {
        flip(inner);
        static_cast<void>(alloc::flush_thread_outbox(::foundation::effects::testing::test().alloc));
    };
    flip_and_end_a_task();
    flip_and_end_a_task();
    core::FixedArray<alloc::AddressWord, 4> blocks{};
    for (core::Index<4> const index : core::IndexRange<4>{})
        blocks.set(index, RawHeap::allocate(::foundation::effects::testing::test(), heap, kWholeChunk));
    for (alloc::AddressWord const block : blocks)
        RawHeap::release(::foundation::effects::testing::test(), heap, kWholeChunk, block);
    heap.flush_bins();
    flip_and_end_a_task();
    flip_and_end_a_task();
    CRUCIBLE_TEST_ASSERT(inner, has_waiting_box(heap));
}

// The threads take turns, because one purger at a time steps.  Then all of them sleep.
void boxes_in_the_chain_hold_no_flip(TestRunnerCtx const& test) {
    // More heaps than the visits with pages of one step.
    constexpr std::uint32_t kOffers = 5;
    static_assert(kOffers > alloc::kVisitsOfStep);
    static_cast<void>(run_in_child(test, []() noexcept {
        TestRunnerCtx const inner = test_ctx();
        Company company{};
        // The first service opens the chain, and no other one comes.
        static_cast<void>(heap_of_thread());
        static_cast<void>(RootTesting::serve_boxes(::foundation::effects::testing::test()));
        ::fixy::BgLoadCtx const bg{::foundation::effects::testing::bg()};
        auto const make_thread = [&company](std::uint32_t number) noexcept {
            return [&company, number]() noexcept {
                wait_for_count(company.ready, number);
                offer_a_box(test_ctx(), heap_of_thread());
                static_cast<void>(company.ready.fetch_add_acq_rel(1));
                wait_for_count(company.is_over, 1);
                return std::uint32_t{0};
            };
        };
        auto const joined =
            ::fixy::thread::run_joined(bg, ::fixy::thread::ThreadOptions{}, make_thread(0), make_thread(1),
                                       make_thread(2), make_thread(3), make_thread(4), [&company]() noexcept {
                                           wait_for_count(company.ready, kOffers);
                                           for (std::uint32_t count = 0; count < 2 * kFlips; ++count)
                                               flip(test_ctx());
                                           company.is_over.store_release(1);
                                           return std::uint32_t{0};
                                       });
        CRUCIBLE_TEST_ASSERT(inner, joined.is_ok());
    }));
    pass(test, "  boxes_in_the_chain_hold_no_flip: PASSED\n");
}

// The calling thread plays a purger that a fork stops in the middle of its visit.
void child_ends_the_visit_of_its_parent(TestRunnerCtx const& test) {
    static_cast<void>(run_in_child(test, []() noexcept {
        TestRunnerCtx const inner = test_ctx();
        alloc::HeapState& heap = heap_of_thread();
        Work work{heap};
        Blocks blocks{};
        work.fill(blocks);
        // A visit comes only to a heap that did not see the last flips.
        for (std::uint32_t count = 0; count < alloc::kFlipsToRest; ++count)
            flip(inner);
        RawHeap::with_closed_gate(::foundation::effects::testing::test(), heap, [&inner, &work, &blocks]() noexcept {
            static_cast<void>(run_in_child(inner, [&work, &blocks]() noexcept {
                TestRunnerCtx const child = test_ctx();
                work.free_most(blocks);
                std::size_t offered = 0;
                for (std::uint32_t count = 0; count < kFlips; ++count)
                    offered += visit_up_to_the_flip(child);
                // The parent holds the frames of most of these pages too, and the kernel takes none of those.  So the
                // count of the offers tells that the visits of the child run.
                CRUCIBLE_TEST_ASSERT(child, offered >= kBlocks / 4 - most_kept_pages());
                work.refill(blocks);
                work.free_each(blocks);
            }));
        });
        // The gate of the parent is open again.
        work.free_most(blocks);
        work.refill(blocks);
        work.free_each(blocks);
    }));
    pass(test, "  child_ends_the_visit_of_its_parent: PASSED\n");
}

// A child of a fork with no hook, whose own purger steps with no pause while the thread that forked makes the repair.
// The fork stopped the visit of the parent in its body, so the repair empties the boxes and marks the chunks.  The purger
// of the child can visit the same heap only behind that work.  The gate of the calling thread and the wiped canary stand
// for the fork.  Many chunks make the repair long, so the purger meets it in one of three rounds.  ThreadSanitizer then
// reports a visit before the end of the repair as a race.  No other build sees it, so it runs the path two times only.
void repair_of_a_child_ends_before_a_visit_of_its_purger(TestRunnerCtx const& test) {
    static_cast<void>(run_in_child(test, []() noexcept {
#if defined(__SANITIZE_THREAD__)
        constexpr std::uint32_t kRounds = 10;
#else
        constexpr std::uint32_t kRounds = 2;
#endif
        constexpr std::size_t kChunks = 2000;
        constexpr alloc::SizeClass kWholeChunk = alloc::SizeClass::constant<alloc::kSizeClassCount>();
        TestRunnerCtx const inner = test_ctx();
        core::Atomic<std::uint32_t> started{0};
        core::Atomic<std::uint32_t> ended{0};
        core::Atomic<std::uint32_t> stopped{0};
        ::fixy::BgLoadCtx const bg{::foundation::effects::testing::bg()};
        auto const joined = ::fixy::thread::run_beside(
            bg, ::fixy::thread::ThreadOptions{},
            [&started, &ended, &stopped]() noexcept {
                TestRunnerCtx const own = test_ctx();
                for (std::uint32_t round = 1; round <= kRounds; ++round) {
                    wait_for_count(started, round);
                    while (ended.load_acquire() < round)
                        static_cast<void>(::fixy::pages::with_host_chunk_purger(own, [&own](auto& purger) noexcept {
                            static_cast<void>(purger.step(own, alloc::FlipNews::heaps_too));
                        }));
                    stopped.store_release(round);
                }
            },
            [&inner, &started, &ended, &stopped]() noexcept {
                alloc::HeapState& heap = heap_of_thread();
                for (std::size_t count = 0; count < kChunks; ++count)
                    static_cast<void>(RawHeap::allocate(::foundation::effects::testing::test(), heap, kWholeChunk));
                Work work{heap};
                Blocks blocks{};
                work.fill(blocks);
                Offsets offsets{};
                offsets.publish(blocks);
                work.free_most(blocks);
                for (std::uint32_t round = 1; round <= kRounds; ++round) {
                    for (std::uint32_t count = 0; count < alloc::kFlipsToRest; ++count)
                        flip(inner);
                    RawHeap::with_closed_gate(::foundation::effects::testing::test(), heap, [&]() noexcept {
                        RootTesting::wipe_canary(::foundation::effects::testing::test());
                        started.store_release(round);
                        work.refill(blocks);
                        // Each block is live now, so the kernel finds no offered page of them.
                        ::crucible::test::take_offered_pages_of(offsets);
                        work.free_most(blocks);
                        ended.store_release(round);
                        wait_for_count(stopped, round);
                    });
                }
                work.refill(blocks);
                work.free_each(blocks);
            });
        CRUCIBLE_TEST_ASSERT(inner, joined.is_ok());
    }));
    pass(test, "  repair_of_a_child_ends_before_a_visit_of_its_purger: PASSED\n");
}

// Three threads work and rest in turns beside a purger that steps with no pause.  A rest ends after some
// flips, so a thread wakes at each point of a visit, and one thread ends at each of these points.
void threads_beside_the_visits_keep_their_bytes(TestRunnerCtx const& test) {
    constexpr std::uint32_t kRounds = 24;
    constexpr std::uint32_t kThreads = 3;
    core::Atomic<std::uint32_t> flips{0};
    core::Atomic<std::uint32_t> ended{0};
    auto const make_thread = [&flips, &ended](std::uint32_t flips_of_rest) noexcept {
        return [&flips, &ended, flips_of_rest]() noexcept {
            Blocks blocks{};
            Work work{heap_of_thread()};
            for (std::uint32_t round = 0; round < kRounds; ++round) {
                work.fill(blocks);
                work.free_most(blocks);
                std::uint32_t const start = flips.load_acquire();
                while (core::wrapping_sub(flips.load_acquire(), start) < flips_of_rest)
                    CRUCIBLE_SPIN_PAUSE;
                work.refill(blocks);
                work.free_each(blocks);
            }
            static_cast<void>(ended.fetch_add_acq_rel(1));
            return std::uint32_t{0};
        };
    };
    ::fixy::BgLoadCtx const bg{::foundation::effects::testing::bg()};
    auto const joined = ::fixy::thread::run_joined(bg, ::fixy::thread::ThreadOptions{}, make_thread(2), make_thread(3),
                                                   make_thread(5), [&flips, &ended]() noexcept {
                                                       TestRunnerCtx const inner = test_ctx();
                                                       while (ended.load_acquire() != kThreads) {
                                                           flip(inner);
                                                           static_cast<void>(flips.fetch_add_acq_rel(1));
                                                       }
                                                       return std::uint32_t{0};
                                                   });
    CRUCIBLE_TEST_ASSERT(test, joined.is_ok());
    pass(test, "  threads_beside_the_visits_keep_their_bytes: PASSED\n");
}

}  // namespace

int main() {
    TestRunnerCtx const test = test_ctx();
    first_thread_with_no_helper_registers_no_barrier(test);
    free_memory_brings_no_visit(test);
    small_shortage_takes_only_the_longest_rest(test);
    waking_thread_leaves_the_step_of_the_visits(test);
    quiet_flips_bring_no_visit(test);
    periods_tell_who_sleeps(test);
    visit_leaves_the_step_of_the_thread(test);
    ready_pages_come_from_the_upper_half(test);
    rest_of_a_whole_turn_brings_no_visit(test);
    // The purger of each later child visits heaps at rest, also on a host with free memory.
    make_memory_scarce();
    sleeping_thread_offers_its_free_pages(test);
    zeroed_takes_on_offered_pages_read_zero(test);
    refused_offer_leaves_each_page(test);
    fork_beside_offers_keeps_the_bytes(test);
    links_of_returned_blocks_stay_in_a_shortage(test);
    chunk_with_offered_pages_goes_back_whole(test);
    heap_of_an_ended_thread_gives_its_free_pages_back(test);
    bins_that_go_home_after_a_rest_give_their_pages_back(test);
    refused_barrier_leaves_each_page(test);
    late_filter_ends_the_visits(test);
    threads_in_a_slow_path_hold_no_flip(test);
    boxes_in_the_chain_hold_no_flip(test);
    child_ends_the_visit_of_its_parent(test);
    repair_of_a_child_ends_before_a_visit_of_its_purger(test);
    threads_beside_the_visits_keep_their_bytes(test);
    pass(test, "test_alloc_heaps_at_rest: PASSED\n");
    return 0;
}
