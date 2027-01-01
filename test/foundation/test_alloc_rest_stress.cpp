// Work with drawn sizes beside a purger that steps with no pause (the visits of foundation/alloc/HeapState.h).  Each
// block holds words that name it, so a visit that gives a page of a live block back, or that meets the owner of the
// heap in the middle of a change, loses one.  The tsan preset runs it with no suppression.
//
//   - Two threads free the blocks of each other.  Each post searches for a spare envelope, and the search can change
//     the slabs of the heap of the post.
//   - Four threads take and free blocks of all kinds of slabs, rest for some flips, empty their bins, end, and leave
//     blocks to the next life.  One run has a purger that only steps, one a purger whose flips the heaps mostly do not
//     hear of, and one a purger that also serves the boxes of the chain.
//   - Forks beside the visits and their calls.  Each child goes on with the heap of the thread that forked, and it can
//     find a gate, a box and a call of its parent.

#include <foundation/alloc/HeapState.h>
#include <foundation/alloc/Layout.h>
#include <foundation/alloc/Outbox.h>
#include <foundation/alloc/Purge.h>
#include <foundation/heap/RawHeap.h>

#include <fixy/Core.h>
#include <fixy/Ctx.h>
#include <fixy/check/Check.h>
#include <fixy/os/ChunkPurger.h>
#include <fixy/os/ClockSource.h>
#include <fixy/os/Process.h>
#include <fixy/os/ThreadTasks.h>
#include <fixy/os/Time.h>
#include <foundation/core/Report.h>
#include <foundation/effects/Effect.h>

#include "philox_stream.h"
#include "rest_work.h"

#include <cstddef>
#include <cstdint>

namespace {

namespace alloc = ::foundation::alloc;
namespace core = ::foundation::core;
namespace os = ::foundation::os;
namespace pages = ::fixy::pages;

using ::crucible::test::Blocks;
using ::crucible::test::class_of_test;
using ::crucible::test::flip;
using ::crucible::test::heap_of_thread;
using ::crucible::test::kBlocks;
using ::crucible::test::kStride;
using ::crucible::test::PhiloxStream;
using ::crucible::test::test_ctx;
using ::crucible::test::Work;
using ::fixy::TestRunnerCtx;
using ::fixy::check::pass;
using ::foundation::heap::RawHeap;

// A sleep of 50 us.  A wait in such sleeps costs few instructions, also when the other side has no CPU for a long time.
void doze() noexcept {
    constexpr std::uint64_t kNanoseconds = 50000;
    ::fixy::BgLoadCtx const bg{::foundation::effects::testing::bg()};
    static_cast<void>(::fixy::time::mint_bounded_sleep<kNanoseconds>(bg).sleep_for(kNanoseconds));
}

// The words that the threads of a case share.
struct Shared final {
    core::Atomic<std::uint32_t> flips{0};
    core::Atomic<std::uint32_t> ended{0};
    core::Atomic<std::uint32_t> arrived{0};
    // The turns that the threads gave to the purger.  It makes one flip at most for each of them, so its work grows with
    // the work of the threads and not with the time that they take.
    core::Atomic<std::uint32_t> turns{0};

    void give_turn() noexcept { static_cast<void>(turns.fetch_add_acq_rel(1)); }
    // Waits for a turn after the ones that the purger used.  False when so many threads ended.
    [[nodiscard]] bool wait_for_turn(std::uint32_t used, std::uint32_t threads) const noexcept {
        while (ended.load_acquire() < threads) {
            if (turns.load_acquire() != used) return true;
            doze();
        }
        return false;
    }
};

// The blocks that a thread takes or frees between two turns of the purger.
constexpr std::size_t kBlocksOfTurn = 64;

// AddressSanitizer makes each round and each fork many times slower, so its build has fewer of them.  The other builds have
// the same code, and ThreadSanitizer and the release builds have each round.
#if defined(__SANITIZE_ADDRESS__)
constexpr bool kIsSlowBuild = true;
#else
constexpr bool kIsSlowBuild = false;
#endif

// How the purger of a case works.
enum class Service : std::uint8_t {
    steps_alone,
    // Two of three flips are ones of the sources alone, and the news of a period comes before every second one of them.
    with_quiet_flips,
    with_the_chain,
};

// Flips one time for each turn of the threads, until so many threads ended.  A turn that comes in a flip starts the next
// one at once, so the purger has no pause while the threads work.
template <Service Way>
void purge_until_ended(Shared& shared, std::uint32_t threads) noexcept {
    TestRunnerCtx const test = test_ctx();
    std::uint32_t used = 0;
    if constexpr (Way != Service::with_the_chain) {
        for (std::uint32_t count = 0; shared.wait_for_turn(used, threads); ++count) {
            used = shared.turns.load_acquire();
            bool const is_quiet = Way == Service::with_quiet_flips && count % 3 != 0;
            if (is_quiet && count % 2 == 0) ::crucible::test::tell_period(test);
            flip(test, is_quiet ? alloc::FlipNews::sources_only : alloc::FlipNews::heaps_too);
            static_cast<void>(shared.flips.fetch_add_acq_rel(1));
        }
    } else {
        // With no decay time, each call of the purger takes a step or serves the chain.
        auto const reader = ::fixy::time::mint_clock_reader<::fixy::ClockSource_v::Monotonic>(test);
        ::fixy::Box<pages::HostChunkPurger> purger =
            pages::mint_host_chunk_purger(test, os::Nanoseconds{std::uint64_t{0}}).expect("one purger");
        while (shared.wait_for_turn(used, threads)) {
            auto const now =
                reader.read(::foundation::effects::extract_bare_from_ctx<::foundation::effects::Effect::Nondet>(test))
                    .expect("the host has a monotonic clock");
            bool const has_flipped = purger->purge(test, now).is_some_and(
                [](alloc::PurgeStep const& step) noexcept { return step.progress == alloc::PurgeProgress::flipped; });
            // The steps up to the flip belong to one turn.
            if (!has_flipped) continue;
            used = shared.turns.load_acquire();
            static_cast<void>(shared.flips.fetch_add_acq_rel(1));
        }
    }
}

// Sleeps for so many flips of the purger of the case, and gives it a turn for each of them.
void rest_for_flips(Shared& shared, std::uint32_t flips) noexcept {
    for (std::uint32_t count = 0; count < flips; ++count) {
        std::uint32_t const before = shared.flips.load_acquire();
        shared.give_turn();
        while (shared.flips.load_acquire() == before)
            doze();
    }
}
// Goes on at once, and the purger has turns all the time.
void spin_for(Shared& shared, std::uint32_t pauses) noexcept {
    for (std::uint32_t pause = 0; pause < pauses; ++pause) {
        if (pause % 64 == 0) shared.give_turn();
        CRUCIBLE_SPIN_PAUSE;
    }
}

// The addresses of the blocks of two threads.
using SharedIndex = core::Index<2 * kBlocks>;
constinit core::FixedArray<core::Atomic<std::uint64_t>, 2 * kBlocks> shared_blocks{};

// Fills an own half of the shared places and frees the blocks of the other half, in rounds.
void post_to_the_peer(Shared& shared, std::size_t self) noexcept {
    constexpr std::uint32_t kRounds = kIsSlowBuild ? 40 : 200;
    TestRunnerCtx const test = test_ctx();
    alloc::HeapState& heap = heap_of_thread();
    std::uint32_t meetings = 0;
    auto const meet = [&shared, &meetings]() noexcept {
        static_cast<void>(shared.arrived.fetch_add_acq_rel(1));
        ++meetings;
        while (shared.arrived.load_acquire() < 2 * meetings)
            doze();
    };
    for (std::uint32_t round = 0; round < kRounds; ++round) {
        for (std::size_t number = 0; number < kBlocks; ++number) {
            if (number % kBlocksOfTurn == 0) shared.give_turn();
            alloc::AddressWord const block = RawHeap::allocate(test.cap(), heap, class_of_test());
            RawHeap::write_first_word(test.cap(), block, number + round);
            shared_blocks.with_element(SharedIndex::mask(self * kBlocks + number),
                                       [block](core::Atomic<std::uint64_t>& cell) noexcept {
                                           cell.store_release(static_cast<std::uint64_t>(block));
                                       });
        }
        meet();
        for (std::size_t step = 0; step < kBlocks; ++step) {
            if (step % kBlocksOfTurn == 0) shared.give_turn();
            std::size_t const number = step * kStride % kBlocks;
            alloc::AddressWord const block{shared_blocks.with_element(
                SharedIndex::mask((1 - self) * kBlocks + number),
                [](core::Atomic<std::uint64_t> const& cell) noexcept { return cell.load_acquire(); })};
            CRUCIBLE_TEST_ASSERT(test, RawHeap::read_first_word(test.cap(), block) == number + round);
            RawHeap::release_any(test.cap(), heap, class_of_test(), block);
        }
        meet();
    }
    static_cast<void>(shared.ended.fetch_add_acq_rel(1));
}

void posts_beside_the_visits(TestRunnerCtx const& test) {
    Shared shared{};
    ::fixy::BgLoadCtx const bg{::foundation::effects::testing::bg()};
    auto const joined = ::fixy::thread::run_joined(
        bg, ::fixy::thread::ThreadOptions{},
        [&shared]() noexcept {
            post_to_the_peer(shared, 0);
            return std::uint32_t{0};
        },
        [&shared]() noexcept {
            post_to_the_peer(shared, 1);
            return std::uint32_t{0};
        },
        [&shared]() noexcept {
            purge_until_ended<Service::steps_alone>(shared, 2);
            return std::uint32_t{0};
        });
    CRUCIBLE_TEST_ASSERT(test, joined.is_ok());
    pass(test, "  posts_beside_the_visits: PASSED\n");
}

// A block with the draw that gives its size and its words, or no block for the draw 0.
struct Held final {
    alloc::AddressWord block{};
    std::uint64_t draw = 0;
};

// Most blocks are small, some are medium, and a few are large runs.
[[nodiscard]] alloc::SizeClass class_of_draw(std::uint64_t draw) noexcept {
    std::uint64_t const kind = draw % 64;
    std::uint64_t const place = draw >> 8;
    std::uint64_t const bytes = kind < 40 ? 16 + place % 2048
                              : kind < 60 ? 2048 + place % 60000
                                          : 65536 + place % 400000;
    return alloc::class_of_rounded_bytes(core::ByteCount{std::size_t{bytes}}).expect("each drawn size has a class");
}

// Calls the body with the offset of a word on each page of the block, and of its last word.
template <class Body>
void for_each_word(alloc::SizeClass size_class, Body const& body) noexcept {
    constexpr std::uint64_t kPage = 4096;
    std::uint64_t const bytes = alloc::slot_bytes(size_class).raw();
    for (std::uint64_t offset = 0; offset < bytes; offset += kPage)
        body(offset);
    body(bytes - sizeof(std::uint64_t));
}

[[nodiscard]] Held take_block(alloc::HeapState& heap, std::uint64_t draw) noexcept {
    TestRunnerCtx const test = test_ctx();
    alloc::SizeClass const size_class = class_of_draw(draw);
    alloc::AddressWord const block = RawHeap::allocate(test.cap(), heap, size_class);
    for_each_word(size_class, [&test, block, draw](std::uint64_t offset) noexcept {
        RawHeap::write_first_word(test.cap(), alloc::AddressWord{static_cast<std::uint64_t>(block) + offset},
                                  draw + offset);
    });
    return Held{block, draw};
}
void free_block(alloc::HeapState& heap, Held const& held) noexcept {
    if (held.draw == 0) return;
    TestRunnerCtx const test = test_ctx();
    alloc::SizeClass const size_class = class_of_draw(held.draw);
    for_each_word(size_class, [&test, &held](std::uint64_t offset) noexcept {
        alloc::AddressWord const word{static_cast<std::uint64_t>(held.block) + offset};
        CRUCIBLE_TEST_ASSERT(test, RawHeap::read_first_word(test.cap(), word) == held.draw + offset);
    });
    RawHeap::release_any(test.cap(), heap, size_class, held.block);
}

constexpr std::uint32_t kWorkers = 4;
constexpr std::uint32_t kLives = 10;
constexpr std::size_t kHeld = 512;
using HeldIndex = core::Index<kHeld>;

// The blocks that the last life of each worker left.  The next one frees them, mostly into another heap.
constexpr std::size_t kLeft = 32;
using LeftIndex = core::Index<kWorkers * kLeft>;
constinit core::FixedArray<Held, kWorkers * kLeft> left_blocks{};

void live_once(Shared& shared, std::uint64_t worker, std::uint64_t life) noexcept {
    alloc::HeapState& heap = heap_of_thread();
    PhiloxStream draws{worker * 1000 + life + 1};
    for (std::size_t number = 0; number < kLeft; ++number) {
        LeftIndex const place = LeftIndex::mask(worker * kLeft + number);
        free_block(heap, left_blocks.at(place));
        left_blocks.set(place, Held{});
    }
    core::FixedArray<Held, kHeld> held{};
    for (std::uint32_t phase = 0; phase < 8; ++phase) {
        for (std::uint32_t step = 0; step < 1200; ++step) {
            if (step % kBlocksOfTurn == 0) shared.give_turn();
            std::uint64_t const draw = draws.next_wide() | 1;
            HeldIndex const index = HeldIndex::mask(draw >> 40);
            free_block(heap, held.at(index));
            // The odd phases free more than they take.
            bool const has_block = phase % 2 == 0 || (draw >> 20) % 4 == 0;
            held.set(index, has_block ? take_block(heap, draw) : Held{});
        }
        rest_for_flips(shared, draws.next_word() % 6);
        spin_for(shared, draws.next_word() % 3000);
        std::uint32_t const way = draws.next_word() % 4;
        if (way == 0) heap.flush_bins();
        if (way == 1) static_cast<void>(alloc::flush_thread_outbox(::foundation::effects::testing::test().alloc));
    }
    std::size_t left = 0;
    for (HeldIndex const index : core::IndexRange<kHeld>{}) {
        if (index.raw() % 11 == 0 && left < kLeft) {
            left_blocks.set(LeftIndex::mask(worker * kLeft + left), held.at(index));
            ++left;
        } else {
            free_block(heap, held.at(index));
        }
    }
}

// Each life is a thread of its own, so the heaps end and come back.
void run_lives(Shared& shared, std::uint64_t worker) noexcept {
    ::fixy::BgLoadCtx const bg{::foundation::effects::testing::bg()};
    for (std::uint64_t life = 0; life < kLives; ++life) {
        auto const joined =
            ::fixy::thread::run_joined(bg, ::fixy::thread::ThreadOptions{}, [&shared, worker, life]() noexcept {
                live_once(shared, worker, life);
                return std::uint32_t{0};
            });
        CRUCIBLE_TEST_ASSERT(test_ctx(), joined.is_ok());
    }
    static_cast<void>(shared.ended.fetch_add_acq_rel(1));
}

template <Service Way>
void mixed_work_beside_the_visits(TestRunnerCtx const& test) {
    Shared shared{};
    ::fixy::BgLoadCtx const bg{::foundation::effects::testing::bg()};
    auto const make_worker = [&shared](std::uint64_t worker) noexcept {
        return [&shared, worker]() noexcept {
            run_lives(shared, worker);
            return std::uint32_t{0};
        };
    };
    auto const joined = ::fixy::thread::run_joined(bg, ::fixy::thread::ThreadOptions{}, make_worker(0), make_worker(1),
                                                   make_worker(2), make_worker(3), [&shared]() noexcept {
                                                       purge_until_ended<Way>(shared, kWorkers);
                                                       return std::uint32_t{0};
                                                   });
    CRUCIBLE_TEST_ASSERT(test, joined.is_ok());
    if constexpr (Way == Service::steps_alone) {
        pass(test, "  mixed_work_beside_steps: PASSED\n");
    } else if constexpr (Way == Service::with_quiet_flips) {
        pass(test, "  mixed_work_beside_quiet_flips: PASSED\n");
    } else {
        pass(test, "  mixed_work_beside_the_chain: PASSED\n");
    }
}

#if !defined(__SANITIZE_THREAD__)
// The blocks of the thread that forks, which its child has too.
constinit Blocks fork_blocks{};

// The child has no purger when the fork met a step of the one of its parent.
void go_on_in_the_child() noexcept {
    Work work{heap_of_thread()};
    for (std::uint32_t turn = 0; turn < 3; ++turn) {
        work.refill(fork_blocks);
        static_cast<void>(pages::with_host_chunk_purger(test_ctx(), [](auto& purger) noexcept {
            for (std::uint32_t steps = 0; steps < 8; ++steps)
                static_cast<void>(purger.step(test_ctx(), alloc::FlipNews::heaps_too));
        }));
        work.free_most(fork_blocks);
        heap_of_thread().flush_bins();
    }
    work.refill(fork_blocks);
    work.free_each(fork_blocks);
}

void forks_beside_the_visits(TestRunnerCtx const& test) {
    Shared shared{};
    ::fixy::BgLoadCtx const bg{::foundation::effects::testing::bg()};
    auto const joined = ::fixy::thread::run_beside(
        bg, ::fixy::thread::ThreadOptions{},
        [&shared]() noexcept { purge_until_ended<Service::steps_alone>(shared, 1); },
        [&shared]() noexcept {
            constexpr std::uint32_t kForks = kIsSlowBuild ? 12 : 60;
            Work work{heap_of_thread()};
            for (std::uint32_t fork = 0; fork < kForks; ++fork) {
                work.fill(fork_blocks);
                work.free_most(fork_blocks);
                // The visits of the rest come now, and each fork meets another point of them.
                rest_for_flips(shared, alloc::kFlipsToRest);
                spin_for(shared, fork * 37 % 900);
                ::fixy::process::ChildReport const report =
                    ::fixy::process::wait(
                        ::fixy::process::spawn_child(
                            test_ctx(),
                            [](::fixy::process::ForkedChild const& /*forked*/) noexcept { go_on_in_the_child(); })
                            .expect("the test starts a child"))
                        .expect("the test waits for its child");
                if (!report.is_exit_with(0)) core::report(core::Sink::Err, "{}\n", report.output());
                CRUCIBLE_TEST_ASSERT(test_ctx(), report.is_exit_with(0));
                work.refill(fork_blocks);
                work.free_each(fork_blocks);
            }
            static_cast<void>(shared.ended.fetch_add_acq_rel(1));
        });
    CRUCIBLE_TEST_ASSERT(test, joined.is_ok());
    pass(test, "  forks_beside_the_visits: PASSED\n");
}
#endif

}  // namespace

int main() {
    TestRunnerCtx const test = test_ctx();
    // The purger visits heaps at rest only while memory is scarce.
    ::crucible::test::make_memory_scarce();
    posts_beside_the_visits(test);
    mixed_work_beside_the_visits<Service::steps_alone>(test);
    mixed_work_beside_the_visits<Service::with_quiet_flips>(test);
    mixed_work_beside_the_visits<Service::with_the_chain>(test);
#if defined(__SANITIZE_THREAD__)
    core::report(core::Sink::Err, "forks_beside_the_visits: SKIPPED (ThreadSanitizer refuses threads in a child of a "
                                  "process with threads)\n");
#else
    forks_beside_the_visits(test);
#endif
    pass(test, "test_alloc_rest_stress: PASSED\n");
    return 0;
}
