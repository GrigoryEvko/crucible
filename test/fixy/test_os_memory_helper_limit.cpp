// Stops of the memory helper beside threads that work and sleep, and its answers at a true limit of a cgroup (scarce
// memory of fixy/os/MemoryHelper.h).
//
//   - The process lives in a group inside of a group.  First the inner group alone has a limit, and then the outer one
//     alone.  Each time the group hits its limit, and the helper finds the shortage.  So it watches both levels.
//   - Then both groups have a limit.  Threads free most of their blocks and sleep, the helper offers pages, and each
//     block that a thread takes or keeps has its bytes.  Another thread turns the helper off and on again, 40 times or
//     more, until 20 of these stops came in the middle of an answer to a hit.  Each stop ends the helper.  A build with
//     AddressSanitizer needs half of both counts.
//   - The helper of a program that states no setting offers the pages of threads that slept before its start.  It does so
//     also while another purger of the host lives and waits out its period, and in its own first period.
//   - In a program with no limit, such a helper tells the heaps of no period, so no thread pays for the news, and it
//     offers no page.  A limit that comes later still gets its answer at the first hit.  With a limit from the start, the
//     heaps hear of periods, and some pages of sleeping threads stand offered before any hit, also while another purger of
//     the host lives.
//   - The process ends while the helper answers a hit.
//   - The same stops with no limit.  A build with ThreadSanitizer runs only this case, because the helper gets no table
//     of descriptors there and watches nothing.
//   - After the last stop, the process has as many threads and open files as before the first start.
//   - The start of the test ends the groups that an ended test left.
// A build with a watch runs nothing on a host that gives the test no group or no view of its own of the cgroups, and the
// test then gives its skip code.

#include <fixy/os/MemoryHelper.h>

#include <fixy/Core.h>
#include <fixy/Ctx.h>
#include <fixy/check/Check.h>
#include <fixy/os/ChunkPurger.h>
#include <fixy/os/ClockSource.h>
#include <fixy/os/Pages.h>
#include <fixy/os/Process.h>
#include <fixy/os/ThreadTasks.h>
#include <fixy/os/Time.h>
#include <foundation/alloc/HeapState.h>
#include <foundation/alloc/Purge.h>
#include <foundation/alloc/Spans.h>
#include <foundation/core/Report.h>
#include <foundation/effects/Effect.h>
#include <foundation/heap/RootTesting.h>
#include <foundation/os/Directory.h>
#include <foundation/os/PageSource.h>
#include <foundation/os/PathText.h>

#include "../foundation/philox_stream.h"
#include "../foundation/rest_work.h"
#include "../skipped_test.h"
#include "limited_group.h"

#include <cstddef>
#include <cstdint>
#include <utility>

namespace {

namespace alloc = ::foundation::alloc;
namespace core = ::foundation::core;
namespace eff = ::foundation::effects;
namespace fp = ::fixy::process;
namespace os = ::foundation::os;
namespace pages = ::fixy::pages;
using ::crucible::test::Blocks;
using ::crucible::test::heap_of_thread;
using ::crucible::test::PhiloxStream;
using ::crucible::test::Work;
using pages::MemoryHelper;
using test_limited_group::GroupLevel;
using test_limited_group::LastWrite;

#if defined(__SANITIZE_THREAD__)
constexpr bool kHasWatch = false;
#else
constexpr bool kHasWatch = true;
#endif

constexpr ::fixy::TestRunnerCtx kTest{eff::testing::test()};
[[nodiscard]] constexpr ::fixy::BgLoadCtx grant_setter() noexcept { return ::fixy::BgLoadCtx{eff::testing::bg()}; }

constexpr std::uint64_t kMicrosecond = 1000;
constexpr std::uint64_t kMillisecond = 1000 * kMicrosecond;
constexpr std::uint64_t kLongestSleep = 100 * kMillisecond;
constexpr fp::WaitLimit kLongestCase{120000};

constexpr std::uint32_t kSleepers = 8;
// The stops of a case: at least so many, and then more until enough of them came in a shortage.  The kernel can hold the
// taker for up to two seconds when its group is far over the limit, and no stop meets a shortage in that time.  So a
// fixed count of stops promises nothing.  On a full CPU, a stop takes up to 0.6 s, so the most stops end in the time of a
// case.  AddressSanitizer makes each stop slower, so its build has half as many.
#if defined(__SANITIZE_ADDRESS__)
constexpr std::uint32_t kLeastStops = 20;
constexpr std::uint32_t kStopsInAShortage = 10;
#else
constexpr std::uint32_t kLeastStops = 40;
constexpr std::uint32_t kStopsInAShortage = 20;
#endif
constexpr std::uint32_t kMostStops = 120;
// The room of a group, and the memory that one round of a taker writes, which is more than that.
constexpr std::uint64_t kRoom = std::uint64_t{6} << 20;
constexpr std::uint64_t kFreshBytes = std::uint64_t{24} << 20;
// The most memory of a taker that stops at the shortage.  A group can hold pages of an earlier process when it gets its
// limit, and its use then falls far below the limit.  So a round has to reach the limit from any use.
constexpr std::uint64_t kBytesPastALimit = std::uint64_t{512} << 20;
// The most rounds of a wait for something that the kernel or the helper does.  Each round sleeps for a millisecond.
constexpr std::uint32_t kMostRounds = 20000;

void sleep_for(std::uint64_t nanoseconds) noexcept {
    static_cast<void>(::fixy::time::mint_bounded_sleep<kLongestSleep>(grant_setter()).sleep_for(nanoseconds));
}

// Waits for a state that another thread or the kernel makes.  False when it does not come.
template <class Question>
[[nodiscard]] bool wait_until(Question const& has_come) noexcept {
    for (std::uint32_t round = 0; round < kMostRounds; ++round) {
        if (has_come()) return true;
        sleep_for(kMillisecond);
    }
    return has_come();
}

[[nodiscard]] bool is_memory_short() noexcept { return !alloc::process_shortage.is_over(); }

[[nodiscard]] std::size_t count_entries(os::AbsoluteCText folder) noexcept {
    std::size_t count = 0;
    bool const is_listed = os::for_each_entry(kTest.cap().io, kTest.cap().block, kTest.cap().nondet, folder,
                                              [&count](os::DirectoryEntry const&) noexcept {
                                                  ++count;
                                                  return os::Visit::proceed;
                                              })
                               .is_ok();
    CRUCIBLE_TEST_ASSERT(kTest, is_listed);
    return count;
}

// The threads and the open files of the process.
struct Census final {
    std::size_t threads = 0;
    std::size_t files = 0;

    [[nodiscard]] friend bool operator==(Census const&, Census const&) noexcept = default;
};
[[nodiscard]] Census count_process() noexcept {
    return Census{.threads = count_entries("/proc/self/task"), .files = count_entries("/proc/self/fd")};
}

// Starts and joins one thread, and waits until the kernel counts it no more.  The first thread of a process can bring
// another one of the sanitizer, which stays.  So a census after this call holds only the threads that stay.
void end_the_first_thread() noexcept {
    auto const [thread] = ::fixy::thread::run_joined(grant_setter(), ::fixy::thread::ThreadOptions{}, []() noexcept {
                              return std::to_underlying(fp::current_thread(kTest));
                          }).expect("the host starts a thread");
    os::AbsolutePathText<48> folder{"/proc/self/task/"};
    CRUCIBLE_TEST_ASSERT(kTest, folder.append_decimal(thread).is_ok());
    CRUCIBLE_TEST_ASSERT(kTest, wait_until([&folder]() noexcept {
                             return os::for_each_entry(
                                        kTest.cap().io, kTest.cap().block, kTest.cap().nondet, folder.c_text(),
                                        [](os::DirectoryEntry const&) noexcept { return os::Visit::proceed; })
                                 .is_err();
                         }));
}

// The words of the threads of a case.
struct Shared final {
    core::Atomic<std::uint32_t> resting{0};
    core::Atomic<std::uint32_t> is_ready{0};
    core::Atomic<std::uint32_t> is_over{0};
    core::Atomic<std::uint64_t> naps{0};
    core::Atomic<std::uint64_t> stops{0};
    core::Atomic<std::uint64_t> stops_in_a_shortage{0};
    // Only the thread that stops the helper writes the two times.
    core::Atomic<std::uint64_t> longest_stop{0};
    core::Atomic<std::uint64_t> time_of_stops{0};
};

// Fills a heap, frees most of it, sleeps, and takes the blocks again, up to the end of the case.  Work reads the number
// of each block before it frees the block.
void work_and_sleep(Shared& shared, std::uint64_t number) noexcept {
    PhiloxStream draws{number + 1};
    Blocks blocks{};
    Work work{heap_of_thread()};
    bool is_first = true;
    while (shared.is_over.load_acquire() == 0) {
        work.fill(blocks);
        work.free_most(blocks);
        if (is_first) static_cast<void>(shared.resting.fetch_add_acq_rel(1));
        is_first = false;
        sleep_for((1 + draws.next_word() % 40) * kMillisecond);
        static_cast<void>(shared.naps.fetch_add_acq_rel(1));
        work.refill(blocks);
        work.free_each(blocks);
    }
}

// Limits one group to its present use, takes memory until the kernel counts a hit of that group and the helper tells the
// shortage, and ends the limit.  The other group has no limit, so the event is the one of this level.
void meet_the_limit_of(GroupLevel level) noexcept {
    CRUCIBLE_TEST_ASSERT(kTest, wait_until([]() noexcept { return !is_memory_short(); }));
    std::uint64_t const before = test_limited_group::count_hits(level);
    CRUCIBLE_TEST_ASSERT(kTest, test_limited_group::limit_group(level, kRoom));
    bool const has_answer = wait_until([level, before]() noexcept {
        test_limited_group::touch_fresh_bytes(kBytesPastALimit, LastWrite::before_shortage);
        return is_memory_short() && test_limited_group::count_hits(level) > before;
    });
    CRUCIBLE_TEST_ASSERT(kTest, has_answer && test_limited_group::open_group(level));
}

// Waits until each sleeper holds its blocks.
void wait_for_the_sleepers(Shared const& shared) noexcept {
    CRUCIBLE_TEST_ASSERT(kTest,
                         wait_until([&shared]() noexcept { return shared.resting.load_acquire() == kSleepers; }));
}

// Meets the limit of each group alone, and then limits both and takes fresh memory all the time.
void take_memory(Shared& shared) noexcept {
    meet_the_limit_of(GroupLevel::inner);
    meet_the_limit_of(GroupLevel::outer);
    bool const is_limited = test_limited_group::limit_group(GroupLevel::inner, kRoom)
                         && test_limited_group::limit_group(GroupLevel::outer, kRoom);
    CRUCIBLE_TEST_ASSERT(kTest, is_limited);
    shared.is_ready.store_release(1);
    while (shared.is_over.load_acquire() == 0) {
        test_limited_group::touch_fresh_bytes(kFreshBytes, LastWrite::of_all_bytes);
        sleep_for(200 * kMicrosecond);
    }
}

// Waits for a shortage and then for a random time, at most as long as an answer.  With no watch, only the random time
// passes, up to two periods of the helper.  True when memory is short at the end.
[[nodiscard]] bool wait_for_a_stop(PhiloxStream& draws) noexcept {
    for (std::uint32_t waits = 0; kHasWatch && waits < 400 && !is_memory_short(); ++waits)
        sleep_for(50 * kMicrosecond);
    if constexpr (!kHasWatch) sleep_for(draws.next_word() % 2000 * kMicrosecond);
    for (std::uint32_t pauses = draws.next_word() % 4000; pauses != 0; --pauses)
        CRUCIBLE_SPIN_PAUSE;
    return is_memory_short();
}

// True when enough stops came in a shortage.  With no watch, no stop can.
[[nodiscard]] bool has_met_the_shortages(Shared const& shared) noexcept {
    return !kHasWatch || shared.stops_in_a_shortage.load_acquire() >= kStopsInAShortage;
}

[[nodiscard]] bool needs_a_stop(Shared const& shared) noexcept {
    std::uint64_t const stops = shared.stops.load_acquire();
    return stops < kLeastStops || (stops < kMostStops && !has_met_the_shortages(shared));
}

void stop_and_start(Shared& shared) noexcept {
    PhiloxStream draws{99};
    CRUCIBLE_TEST_ASSERT(kTest, wait_until([&shared]() noexcept { return shared.is_ready.load_acquire() != 0; }));
    while (needs_a_stop(shared)) {
        static_cast<void>(shared.stops.fetch_add_acq_rel(1));
        if (wait_for_a_stop(draws)) static_cast<void>(shared.stops_in_a_shortage.fetch_add_acq_rel(1));
        os::MonotonicStamp const start = os::monotonic_nanoseconds();
        pages::set_memory_helper(grant_setter(), MemoryHelper::off);
        std::uint64_t const nanoseconds =
            os::nanoseconds_since(os::monotonic_nanoseconds(), start).value_or(os::Nanoseconds{std::uint64_t{0}}).raw();
        static_cast<void>(shared.time_of_stops.fetch_add_acq_rel(nanoseconds));
        shared.longest_stop.store_release(core::max(shared.longest_stop.load_acquire(), nanoseconds));
        CRUCIBLE_TEST_ASSERT(kTest, !pages::has_memory_helper() && !is_memory_short());
        pages::set_memory_helper(grant_setter(), MemoryHelper::on);
    }
    // The last helper works for some periods with no stop.
    sleep_for(50 * kMillisecond);
    shared.is_over.store_release(1);
}

void start_the_helper() noexcept {
    pages::set_memory_helper_decay(kTest, os::Nanoseconds{kMillisecond});
    pages::set_memory_helper(grant_setter(), MemoryHelper::on);
}

// The stops beside the sleepers.  Only a build with a watch has the groups and the thread that takes memory.
void run_the_stops() noexcept {
    end_the_first_thread();
    Census const before = count_process();
    start_the_helper();
    Shared shared{};
    auto const make_sleeper = [&shared](std::uint64_t number) noexcept {
        return [&shared, number]() noexcept {
            work_and_sleep(shared, number);
            return std::uint32_t{0};
        };
    };
    auto const joined = ::fixy::thread::run_joined(
        grant_setter(), ::fixy::thread::ThreadOptions{}, make_sleeper(0), make_sleeper(1), make_sleeper(2),
        make_sleeper(3), make_sleeper(4), make_sleeper(5), make_sleeper(6), make_sleeper(7),
        [&shared]() noexcept {
            wait_for_the_sleepers(shared);
            if constexpr (kHasWatch) {
                take_memory(shared);
            } else {
                shared.is_ready.store_release(1);
            }
            return std::uint32_t{0};
        },
        [&shared]() noexcept {
            stop_and_start(shared);
            return std::uint32_t{0};
        });
    CRUCIBLE_TEST_ASSERT(kTest, joined.is_ok());
    pages::set_memory_helper(grant_setter(), MemoryHelper::off);
    core::report(core::Sink::Err, "{} naps, {} starts, {} of {} stops in a shortage\n", shared.naps.load_acquire(),
                 pages::memory_helper_counts().starts, shared.stops_in_a_shortage.load_acquire(),
                 shared.stops.load_acquire());
    core::report(core::Sink::Err, "the longest stop took {} us, and all of them took {} us\n",
                 shared.longest_stop.load_acquire() / kMicrosecond, shared.time_of_stops.load_acquire() / kMicrosecond);
    // A setting starts a helper while the heaps of the sleepers hold more than the limit of a start, which is most of the
    // time.
    CRUCIBLE_TEST_ASSERT(kTest, pages::memory_helper_counts().starts >= shared.stops.load_acquire() / 2);
    // A stop outside of an answer proves nothing at a limit.
    CRUCIBLE_TEST_ASSERT(kTest, has_met_the_shortages(shared));
    // The kernel counts a joined thread for some microseconds more.
    bool const is_as_before = wait_until([&before]() noexcept { return count_process() == before; });
    Census const after = count_process();
    core::report(core::Sink::Err, "{} threads and {} open files before, {} and {} after\n", before.threads,
                 before.files, after.threads, after.files);
    CRUCIBLE_TEST_ASSERT(kTest, is_as_before);
}

void stops_come_in_the_middle_of_an_answer() noexcept {
    CRUCIBLE_TEST_ASSERT(kTest, test_limited_group::enter_inner_group());
    run_the_stops();
}

// The threads that sleep beside an automatic helper, and the pages that they leave free.
constexpr std::uint32_t kThreads = 4;
constexpr std::uint64_t kFreePages = kThreads * (crucible::test::kBlocks / 4 - crucible::test::kLiveBlocks);

// Whether a take started the helper.  A process with one core gets none.
enum class HelperStart : std::uint8_t {
    started,
    has_one_core,
};

// A program that states no setting.  Its threads free most of their blocks and sleep before the helper starts.  Then
// prepare runs, a map of the process starts the helper, and body takes the HelperStart.  At the end, each thread finds the
// bytes of each live block.
template <class Prepare, class Body>
void run_beside_automatic_helper(Prepare const& prepare, Body const& body,
                                 os::Nanoseconds decay = os::Nanoseconds{kMillisecond}) noexcept {
    pages::set_memory_helper_decay(kTest, decay);
    Shared shared{};
    auto const make_sleeper = [&shared]() noexcept {
        return [&shared]() noexcept {
            Blocks blocks{};
            Work work{heap_of_thread()};
            work.fill(blocks);
            work.free_most(blocks);
            static_cast<void>(shared.resting.fetch_add_acq_rel(1));
            // The sleeps are long, so the helper finds whole periods with no run of a thread.
            while (shared.is_over.load_acquire() == 0)
                sleep_for(kLongestSleep);
            work.refill(blocks);
            work.free_each(blocks);
            return std::uint32_t{0};
        };
    };
    auto const joined = ::fixy::thread::run_joined(
        grant_setter(), ::fixy::thread::ThreadOptions{}, make_sleeper(), make_sleeper(), make_sleeper(), make_sleeper(),
        [&shared, &prepare, &body]() noexcept {
            while (shared.resting.load_acquire() < kThreads)
                sleep_for(kMillisecond);
            prepare();
            // No page of the span has a frame, and its map starts the helper.
            alloc::NodeSpan const held =
                alloc::mint_node_span(eff::testing::test().alloc,
                                      alloc::SpanRequest{pages::kAutomaticStartBytes, os::Placement{}})
                    .expect("the host maps a span of the test");
            pages::MemoryHelperCounts const counts = pages::memory_helper_counts();
            bool const has_helper = counts.starts == 1 && counts.cores != pages::HelperCores::one;
            body(has_helper ? HelperStart::started : HelperStart::has_one_core);
            shared.is_over.store_release(1);
            return std::uint32_t{0};
        });
    CRUCIBLE_TEST_ASSERT(kTest, joined.is_ok());
}

// Limits the inner group to its present use, and takes memory until the helper offered three quarters of the free pages of
// the sleepers.  At most the upper half of each heap stands ready before a hit, so these pages need an answer to one.
// Then it ends the limit.
void find_the_offers_at_a_limit(HelperStart start) noexcept {
    // On a busy host, the kernel would move the free pages to the swap before the helper comes.
    CRUCIBLE_TEST_ASSERT(kTest, test_limited_group::take_swap_from_group(GroupLevel::inner));
    CRUCIBLE_TEST_ASSERT(kTest, test_limited_group::limit_group(GroupLevel::inner, kRoom));
    auto const has_offers = []() noexcept {
        test_limited_group::touch_fresh_bytes(kBytesPastALimit, LastWrite::before_shortage);
        return test_limited_group::count_offered_pages(GroupLevel::inner) >= kFreePages * 3 / 4;
    };
    CRUCIBLE_TEST_ASSERT(kTest, start == HelperStart::has_one_core || wait_until(has_offers));
    // The sleepers take their blocks again after this, and at the limit each of them would sleep at its writes.
    CRUCIBLE_TEST_ASSERT(kTest, test_limited_group::open_group(GroupLevel::inner));
}

// At the limit, the helper offers the free pages of the sleepers to the kernel.
void automatic_helper_offers_the_pages_of_sleepers() noexcept {
    CRUCIBLE_TEST_ASSERT(kTest, test_limited_group::enter_inner_group());
    run_beside_automatic_helper([]() noexcept {},
                                [](HelperStart start) noexcept { find_the_offers_at_a_limit(start); });
}

constexpr os::Nanoseconds kHour{std::uint64_t{3600000000000}};

// The first period of the helper takes an hour, so only a watch that opens long before its end finds the hit.
void hit_in_the_first_period_gets_its_answer() noexcept {
    CRUCIBLE_TEST_ASSERT(kTest, test_limited_group::enter_inner_group());
    run_beside_automatic_helper([]() noexcept {}, [](HelperStart start) noexcept { find_the_offers_at_a_limit(start); },
                                kHour);
}

// Another purger of the host lives, as the one of a pipeline does, and it waits out a period of an hour.  So only steps of
// the helper between two steps of that purger can offer the pages.
void answer_comes_beside_another_purger() noexcept {
    CRUCIBLE_TEST_ASSERT(kTest, test_limited_group::enter_inner_group());
    auto const meet_the_limit = [](HelperStart start) noexcept {
        ::fixy::Box<pages::HostChunkPurger> purger =
            pages::mint_host_chunk_purger(kTest, kHour).expect("the helper holds the purger only for a step");
        auto const now = ::fixy::time::mint_clock_reader<::fixy::ClockSource_v::Monotonic>(kTest)
                             .read(kTest.cap().nondet)
                             .expect("the kernel gives a reading of CLOCK_MONOTONIC");
        CRUCIBLE_TEST_ASSERT(kTest, purger->purge(kTest, now).is_none());
        sleep_for(50 * kMillisecond);
        find_the_offers_at_a_limit(start);
        CRUCIBLE_TEST_ASSERT(kTest, purger->time_to_next_step(now) == kHour);
    };
    run_beside_automatic_helper([]() noexcept {}, meet_the_limit);
}

// The periods that the helper told the heaps with no flip.  Each asked flip raises both counts, the asked one first.  So a
// flip between the two reads makes the answer smaller and never larger.
[[nodiscard]] std::uint32_t count_told_periods() noexcept {
    std::uint32_t periods = 0;
    ::foundation::heap::RootTesting::with_host_source(kTest.cap(), [&periods](alloc::ChunkSource& source) noexcept {
        std::uint32_t const told = source.told_epoch();
        periods = core::saturating_sub(told, source.asked_epoch());
    });
    return periods;
}
[[nodiscard]] bool hears_of_periods(HelperStart start) noexcept {
    return start == HelperStart::has_one_core || wait_until([]() noexcept { return count_told_periods() != 0; });
}

// The process sees no limit.  Its heaps hear of no period in a rest of some hundred periods, and no page stands ready.
// Then its group gets a limit.  The first hit still finds the free pages of the sleepers, and from then on the helper
// tells each period.
void limit_that_comes_later_gets_its_answer() noexcept {
    CRUCIBLE_TEST_ASSERT(kTest, test_limited_group::enter_own_view());
    auto const rest_and_meet_a_limit = [](HelperStart start) noexcept {
        for (std::uint32_t sleeps = 0; sleeps < 4; ++sleeps)
            sleep_for(kLongestSleep);
        CRUCIBLE_TEST_ASSERT(kTest, count_told_periods() == 0);
        CRUCIBLE_TEST_ASSERT(kTest, test_limited_group::count_offered_pages(GroupLevel::inner) == 0);
        find_the_offers_at_a_limit(start);
        CRUCIBLE_TEST_ASSERT(kTest, hears_of_periods(start));
    };
    run_beside_automatic_helper([]() noexcept {}, rest_and_meet_a_limit);
}

// Gives the group a limit that nobody reaches.
void set_a_far_limit() noexcept {
    constexpr std::uint64_t kFarAbove = std::uint64_t{4} << 30;
    CRUCIBLE_TEST_ASSERT(kTest, test_limited_group::limit_group(GroupLevel::inner, kFarAbove));
}

// The same with no swap, because the kernel does not count the offer of a page that it moved to the swap.
void set_a_far_limit_with_no_swap() noexcept {
    CRUCIBLE_TEST_ASSERT(kTest, test_limited_group::take_swap_from_group(GroupLevel::inner));
    set_a_far_limit();
}

// The group has a limit before the helper starts, far above its use.  So the heaps hear of periods before the first hit.
void periods_come_with_a_limit() noexcept {
    CRUCIBLE_TEST_ASSERT(kTest, test_limited_group::enter_own_view());
    auto const hear_before_a_hit = [](HelperStart start) noexcept {
        CRUCIBLE_TEST_ASSERT(kTest, hears_of_periods(start));
        CRUCIBLE_TEST_ASSERT(kTest, test_limited_group::count_hits(GroupLevel::inner) == 0);
    };
    run_beside_automatic_helper([]() noexcept { set_a_far_limit(); }, hear_before_a_hit);
}

// The group has such a limit too.  After some periods, pages of the upper half of each heap stand offered, and no hit
// brought them.  More periods bring no page of the lower halves, and the helper stops looking while each thread sleeps.
// Then one more thread fills its heap, frees most of it and sleeps, and its pages come too.  On a host that gives each
// map huge pages, no page stands offered.
void ready_pages_stand_before_a_hit() noexcept {
    CRUCIBLE_TEST_ASSERT(kTest, test_limited_group::enter_own_view());
    bool const has_huge_heaps = pages::read_thp_mode(kTest).ok().is_some_and(
        [](pages::ThpMode mode) noexcept { return mode == pages::ThpMode::always; });
    auto const count_the_pages = [has_huge_heaps](HelperStart start) noexcept {
        auto const count_ready = []() noexcept { return test_limited_group::count_offered_pages(GroupLevel::inner); };
        bool const wants_pages = start == HelperStart::started && !has_huge_heaps;
        bool const has_pages =
            wants_pages && wait_until([&count_ready]() noexcept { return count_ready() >= kFreePages / 8; });
        sleep_for(50 * kMillisecond);
        std::uint64_t const ready = count_ready();
        core::report(core::Sink::Err, "{} of {} free pages stand ready\n", ready, kFreePages);
        CRUCIBLE_TEST_ASSERT(kTest, has_pages == wants_pages && ready <= (wants_pages ? kFreePages * 5 / 8 : 0));
        Blocks blocks{};
        Work work{heap_of_thread()};
        work.fill(blocks);
        work.free_most(blocks);
        // The heap of this thread is as large as the one of each sleeper.
        std::uint64_t const wanted = ready + kFreePages / kThreads / 4;
        bool const has_more =
            wants_pages && wait_until([&count_ready, wanted]() noexcept { return count_ready() >= wanted; });
        CRUCIBLE_TEST_ASSERT(kTest, has_more == wants_pages);
        work.refill(blocks);
        work.free_each(blocks);
        CRUCIBLE_TEST_ASSERT(kTest, test_limited_group::count_hits(GroupLevel::inner) == 0 && !is_memory_short());
    };
    run_beside_automatic_helper([]() noexcept { set_a_far_limit_with_no_swap(); }, count_the_pages);
}

// The pages stand ready also while another purger of the host lives, which takes a step in each millisecond and tells the
// heaps of its flips.
void ready_pages_stand_beside_another_purger() noexcept {
    CRUCIBLE_TEST_ASSERT(kTest, test_limited_group::enter_own_view());
    bool const has_huge_heaps = pages::read_thp_mode(kTest).ok().is_some_and(
        [](pages::ThpMode mode) noexcept { return mode == pages::ThpMode::always; });
    auto const purge_and_count = [has_huge_heaps](HelperStart start) noexcept {
        ::fixy::Box<pages::HostChunkPurger> purger = pages::mint_host_chunk_purger(kTest, os::Nanoseconds{kMillisecond})
                                                         .expect("the helper holds the purger only for a step");
        auto const clock = ::fixy::time::mint_clock_reader<::fixy::ClockSource_v::Monotonic>(kTest);
        auto const has_ready_pages = [&purger, &clock]() noexcept {
            auto const now = clock.read(kTest.cap().nondet).expect("the kernel gives a reading of CLOCK_MONOTONIC");
            static_cast<void>(purger->purge(kTest, now));
            return test_limited_group::count_offered_pages(GroupLevel::inner) >= kFreePages / 8;
        };
        bool const wants_pages = start == HelperStart::started && !has_huge_heaps;
        CRUCIBLE_TEST_ASSERT(kTest, !wants_pages || wait_until(has_ready_pages));
        CRUCIBLE_TEST_ASSERT(kTest, test_limited_group::count_hits(GroupLevel::inner) == 0);
    };
    run_beside_automatic_helper([]() noexcept { set_a_far_limit_with_no_swap(); }, purge_and_count);
}

// Four threads end and leave heaps with live blocks and many free pages, 16 MiB in total, so a helper runs.  The first
// thread then takes memory up to the shortage and ends the process at once.
void process_ends_in_the_middle_of_an_answer() noexcept {
    CRUCIBLE_TEST_ASSERT(kTest, test_limited_group::enter_inner_group());
    start_the_helper();
    constexpr std::uint32_t kLeavers = 4;
    Shared shared{};
    auto const make_leaver = [&shared]() noexcept {
        return [&shared]() noexcept {
            Blocks blocks{};
            Work work{heap_of_thread()};
            work.fill(blocks);
            work.free_most(blocks);
            // A thread that starts after the end of another one takes its heap over, and the process then holds fewer bytes
            // than a start of the helper needs.  So each thread stays until all of them have a heap.
            static_cast<void>(shared.resting.fetch_add_acq_rel(1));
            while (shared.resting.load_acquire() < kLeavers)
                sleep_for(kMillisecond);
            return std::uint32_t{0};
        };
    };
    auto const joined = ::fixy::thread::run_joined(grant_setter(), ::fixy::thread::ThreadOptions{}, make_leaver(),
                                                   make_leaver(), make_leaver(), make_leaver());
    CRUCIBLE_TEST_ASSERT(kTest, joined.is_ok());
    CRUCIBLE_TEST_ASSERT(kTest, alloc::process_held_memory.held() > pages::kHelperStartBytes);
    CRUCIBLE_TEST_ASSERT(kTest, pages::has_memory_helper());
    CRUCIBLE_TEST_ASSERT(kTest, test_limited_group::limit_group(GroupLevel::inner, kRoom));
    CRUCIBLE_TEST_ASSERT(kTest, wait_until([]() noexcept {
                             test_limited_group::touch_fresh_bytes(kBytesPastALimit, LastWrite::before_shortage);
                             return is_memory_short();
                         }));
}

// Runs a case in a child.  True when the case holds.
template <class Body>
[[nodiscard]] bool is_held(core::TextView name, Body body) noexcept {
    fp::Child child = fp::spawn_child(kTest, std::move(body)).expect("the test starts a child");
    fp::ChildReport const report =
        fp::wait_within(std::move(child), kLongestCase).expect("the test waits for its child");
    bool const has_passed = report.is_exit_with(0);
    core::report(core::Sink::Err, "{}", report.output());
    core::report(core::Sink::Out, "  {}: {}\n", name, has_passed ? core::TextView{"PASSED"} : core::TextView{"FAILED"});
    return has_passed;
}

// Runs a case in groups of its own, so they have no limit and each count of them is zero at the start of the case.  The
// kernel can count the last offered pages of a process after its end, and a later case in the same group would see them.
template <class Body>
[[nodiscard]] bool is_held_in_own_groups(core::TextView name, Body body) noexcept {
    CRUCIBLE_TEST_ASSERT(kTest, test_limited_group::make_groups());
    bool const has_passed = is_held(name, std::move(body));
    // The groups go also after a case that failed.
    test_limited_group::remove_groups();
    return has_passed;
}

// Runs the cases that need the groups.
[[nodiscard]] bool hold_at_a_limit() noexcept {
    bool has_passed =
        is_held_in_own_groups("stops_come_in_the_middle_of_an_answer",
                              [] noexcept { stops_come_in_the_middle_of_an_answer(); })
        && is_held_in_own_groups("automatic_helper_offers_the_pages_of_sleepers",
                                 [] noexcept { automatic_helper_offers_the_pages_of_sleepers(); })
        && is_held_in_own_groups("hit_in_the_first_period_gets_its_answer",
                                 [] noexcept { hit_in_the_first_period_gets_its_answer(); })
        && is_held_in_own_groups("answer_comes_beside_another_purger",
                                 [] noexcept { answer_comes_beside_another_purger(); })
        && is_held_in_own_groups("limit_that_comes_later_gets_its_answer",
                                 [] noexcept { limit_that_comes_later_gets_its_answer(); })
        && is_held_in_own_groups("periods_come_with_a_limit", [] noexcept { periods_come_with_a_limit(); })
        && is_held_in_own_groups("ready_pages_stand_before_a_hit", [] noexcept { ready_pages_stand_before_a_hit(); })
        && is_held_in_own_groups("ready_pages_stand_beside_another_purger",
                                 [] noexcept { ready_pages_stand_beside_another_purger(); });
    for (std::uint32_t round = 0; round < 3 && has_passed; ++round) {
        has_passed = is_held_in_own_groups("process_ends_in_the_middle_of_an_answer",
                                           [] noexcept { process_ends_in_the_middle_of_an_answer(); });
    }
    return has_passed;
}

}  // namespace

int main() {
    bool has_passed = false;
    if constexpr (kHasWatch) {
        bool const has_groups = test_limited_group::make_groups();
        bool const has_view = has_groups && test_limited_group::can_child_enter_own_view();
        if (has_groups) test_limited_group::remove_groups();
        if (!has_view) {
            core::report(core::Sink::Out, "[skipped] the host gives the test no {}\n",
                         has_groups ? core::TextView{"view of its own of the cgroups"}
                                    : core::TextView{"group with a limit"});
            return crucible::test::kSkippedExit;
        }
        has_passed = test_limited_group::can_remove_groups_of_ended_child() && hold_at_a_limit();
    } else {
        has_passed = is_held("stops_with_no_watch", [] noexcept { run_the_stops(); });
    }
    CRUCIBLE_TEST_ASSERT(kTest, has_passed);
    ::fixy::check::pass(kTest, "test_os_memory_helper_limit: PASSED\n");
    return 0;
}
