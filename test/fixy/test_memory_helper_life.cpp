// The life of the memory helper beside a fork, the end of the first thread and the end of the process
// (fixy/os/MemoryHelper.h).  Each case runs in a child of its own, because a process has one helper.
//
//   - A child of a fork gets a helper of its own when it takes memory past the limit, and the helper gives
//     the memory back.  The parent keeps its helper.
//   - Forks beside threads that change the setting, and beside a thread that takes while another one is in a step of
//     the purge.  Each fork waits for the moment of its case.  In each child the setting changes and the helper works.
//   - Forks of the first thread beside a thread that changes the setting, before any helper started.  Each child
//     counts the bytes of its parent, and its start is the one of its setting.
//   - A change to on beside threads that map much memory starts the helper.
//   - After a race of changes, takes and large maps, each setting does its work again.
//   - A child of a process whose purger lives on another thread: the helper of the child purges.  A child
//     whose forking thread holds the purger keeps it.
//   - The first thread ends with pthread_exit while the helper lives, before and after the last other thread.
//     The process ends with exit code 0.  Such a process has no helper from then on, and the counts tell it.
//   - exit() ends the process beside a helper in a step.
//   - After off, the kernel counts one thread.
//
// No case writes to a span that it takes.  The pages of the spans would be most of the time of the test, and in a group
// over its memory limit, the kernel puts a thread to sleep that takes a page.
//
// Under AddressSanitizer, each thread takes the lock of the quarantine of freed memory at its end, and the hooks of the
// sanitizer for a fork do not hold that lock.  When a thread of the parent ends at the moment of a fork, the child can
// keep the lock taken, and the first thread that ends in the child then waits for it with no end.  So no thread of the
// parent ends beside a fork there, and forks_meet_the_turn, which ends the helper of the parent beside each fork, runs
// only in the other builds.
//
// ThreadSanitizer refuses a thread start in a child of a process with threads, so a child has no helper there,
// and the cases of a fork do not run.  It also adds threads of its own to a process, and they never end.  So a
// process whose first thread ended stays there with no code of the base too, and those two cases do not run.  The
// case of off runs its rounds there and does not look at the count of the kernel.

#include <fixy/os/MemoryHelper.h>

#include <fixy/Core.h>
#include <fixy/Ctx.h>
#include <fixy/check/Check.h>
#include <fixy/os/ChunkPurger.h>
#include <fixy/os/GrantKey.h>
#include <fixy/os/OwnedThread.h>
#include <fixy/os/Process.h>
#include <fixy/os/Sched.h>
#include <fixy/os/ThreadTasks.h>
#include <fixy/os/Time.h>
#include <foundation/Quarantine.h>
#include <foundation/alloc/HeldMemory.h>
#include <foundation/alloc/Spans.h>
#include <foundation/core/List.h>
#include <foundation/core/Report.h>
#include <foundation/effects/Effect.h>
#include <foundation/heap/RootTesting.h>
#include <foundation/os/Directory.h>
#include <foundation/os/PageSource.h>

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
using pages::has_memory_helper;
using pages::MemoryHelper;

constexpr ::fixy::TestRunnerCtx kTest{eff::testing::test()};
[[nodiscard]] constexpr ::fixy::BgLoadCtx grant_setter() noexcept { return ::fixy::BgLoadCtx{eff::testing::bg()}; }

constexpr std::uint64_t kMillisecond = 1000000;
constexpr std::size_t kSpanBytes = std::size_t{16} << 20;
// The waits of a child end before its limit, so a child that waits in vain tells what it saw.
constexpr std::uint32_t kMostWaits = 10000;
constexpr fp::WaitLimit kLongestCase{60000};
constexpr fp::WaitLimit kLongestChild{20000};
static_assert(kSpanBytes > pages::kHelperStartBytes.raw());

// A build with one of the two sanitizers runs few rounds of each case.  Under AddressSanitizer, each take and each end of
// a span writes the shadow of the span, which is 2 MiB for 16 MiB, and the end of a process looks for leaks.  Under
// ThreadSanitizer, a start of the helper needs about 20 ms, and an exit needs about a second.  The rounds there look for
// wrong uses of memory, for data races and for a thread that nobody joined, and some of them show each.  The builds with
// no sanitizer have the many rounds that meet a rare order of the threads.
#if defined(__SANITIZE_THREAD__) || defined(__SANITIZE_ADDRESS__)
constexpr bool kHasSanitizer = true;
#else
constexpr bool kHasSanitizer = false;
#endif

// The kernel counts a joined thread in about one of three rounds when off does not wait for its exit.
constexpr std::uint32_t kOffRounds = 200;
constexpr std::uint32_t kExitRounds = kHasSanitizer ? 10 : 50;

// A span with no value in its bytes, so the take writes no page.  A zero in each byte would cost a page fault for each
// page of a free span, and a group over its memory limit sleeps at such faults.
[[nodiscard]] alloc::UnwrittenSpan take_a_span(std::size_t bytes, os::Placement placement = os::Placement{}) noexcept {
    alloc::SpanRequest const request{::fixy::ByteCount{bytes}, placement};
    return ::foundation::heap::RootTesting::take_unwritten_span(kTest.cap(), request)
        .expect("the host maps a span of the test");
}
// One take of such a span passes the limit.
[[nodiscard]] alloc::UnwrittenSpan take_a_wide_span(os::Placement placement = os::Placement{}) noexcept {
    return take_a_span(kSpanBytes, placement);
}

[[nodiscard]] std::uint64_t count_starts() noexcept { return pages::memory_helper_counts().starts; }

void sleep_for_a_millisecond() noexcept {
    static_cast<void>(::fixy::time::mint_bounded_sleep<kMillisecond>(grant_setter()).sleep_for(kMillisecond));
}

template <class Condition>
void wait_until(Condition const& condition) noexcept {
    for (std::uint32_t waits = 0; !condition(); ++waits) {
        if (waits == kMostWaits) {
            pages::MemoryHelperCounts const counts = pages::memory_helper_counts();
            core::report(
                core::Sink::Err, "the process holds {} bytes, with {} starts, {} refused ones and a helper: {}\n",
                alloc::process_held_memory.held().raw(), counts.starts, counts.refused_starts, has_memory_helper());
        }
        CRUCIBLE_TEST_ASSERT(kTest, waits < kMostWaits && "the helper did not do its work");
        sleep_for_a_millisecond();
    }
}

void set_helper(MemoryHelper setting, std::uint64_t decay) noexcept {
    pages::set_memory_helper_decay(kTest, os::Nanoseconds{decay});
    pages::set_memory_helper(grant_setter(), setting);
}

template <class Body>
void require_clean_child(fp::WaitLimit limit, Body body) noexcept {
    fp::Child child = fp::spawn_child(kTest, std::move(body)).expect("the test starts a child");
    fp::ChildReport const report = fp::wait_within(std::move(child), limit).expect("the test waits for its child");
    bool const is_clean = report.is_exit_with(0);
    if (!is_clean) {
        core::report(core::Sink::Err, "the child {} and wrote:\n{}\n",
                     report.is_ended_at_limit() ? core::TextView{"ran past its limit"} : core::TextView{"failed"},
                     report.output());
    }
    CRUCIBLE_TEST_ASSERT(kTest, is_clean);
}

// The work of a child: it frees more than the limit, and only a helper of its own gives that back.  The child can
// start with free spans of its parent, and its take then maps nothing.  A span that a lost thread held stays in
// the count, so the child waits until the count is lower by its own span.
void use_a_helper_of_its_own() noexcept {
    std::size_t held = 0;
    {
        alloc::UnwrittenSpan const own = take_a_wide_span();
        held = alloc::process_held_memory.held().raw();
    }
    CRUCIBLE_TEST_ASSERT(kTest, count_starts() != 0);
    wait_until([held] noexcept { return alloc::process_held_memory.held().raw() + kSpanBytes <= held; });
    pages::set_memory_helper(grant_setter(), MemoryHelper::off);
    CRUCIBLE_TEST_ASSERT(kTest, !has_memory_helper());
}

[[maybe_unused]] void child_starts_a_helper_of_its_own() noexcept {
    set_helper(MemoryHelper::on, kMillisecond);
    // The live span keeps the helper of the parent alive.
    alloc::UnwrittenSpan const live = take_a_wide_span();
    CRUCIBLE_TEST_ASSERT(kTest, has_memory_helper());
    for (std::uint32_t fork = 0; fork < 8; ++fork) {
        require_clean_child(kLongestChild, [] noexcept {
            CRUCIBLE_TEST_ASSERT(kTest, !has_memory_helper() && count_starts() == 0);
            alloc::UnwrittenSpan const own = take_a_wide_span();
            CRUCIBLE_TEST_ASSERT(kTest, has_memory_helper() && count_starts() == 1);
            pages::set_memory_helper(grant_setter(), MemoryHelper::off);
            CRUCIBLE_TEST_ASSERT(kTest, !has_memory_helper());
        });
    }
    CRUCIBLE_TEST_ASSERT(kTest, has_memory_helper() && count_starts() == 1);
}

// Moves the calling thread to a CPU of a memory node other than the named one.  On a host with the CPUs of one node,
// the thread stays on that node.  It keeps its last CPU until the end of its process.
[[maybe_unused]] void leave_the_node(os::NumaNodeId node) noexcept {
    namespace sc = ::fixy::atom::syscall;
    auto const read_key = ::fixy::mint_grant_key<sc::SyscallId::sched_getaffinity>(grant_setter());
    auto const set_key = ::fixy::mint_grant_key<sc::SyscallId::sched_setaffinity>(grant_setter());
    auto const cpus =
        ::fixy::sched::read_affinity(grant_setter(), read_key).expect("the kernel gives the CPUs of the thread");
    for (::fixy::CpuIndex const cpu : cpus) {
        ::fixy::sched::apply_affinity_to_cpu(grant_setter(), read_key, set_key, cpu)
            .expect("the thread can use each CPU of its mask")
            .keep();
        if (os::current_node().expect("the kernel gives the node of the thread") != node) return;
    }
}

// The child gives a span of its parent back and takes it again.  It maps nothing, and no span was free at the
// fork, so only its first take can start the helper.  The free spans of each node stand apart, and the kernel can start
// the child on another node.  So both takes name node 0, which each host has, and the child leaves that node.
[[maybe_unused]] void child_that_maps_nothing_has_a_helper() noexcept {
    constexpr os::NumaNodeId kNodeZero = os::NumaNodeId::constant<0>();
    pages::set_memory_helper(grant_setter(), MemoryHelper::on);
    core::Option<alloc::UnwrittenSpan> live = core::some(take_a_wide_span(os::Placement::on_node(kNodeZero)));
    require_clean_child(kLongestChild, [&live] noexcept {
        std::size_t const held = alloc::process_held_memory.held().raw();
        live = core::none;
        CRUCIBLE_TEST_ASSERT(kTest, !has_memory_helper() && count_starts() == 0);
        leave_the_node(kNodeZero);
        alloc::UnwrittenSpan const again = take_a_wide_span(os::Placement::on_node(kNodeZero));
        CRUCIBLE_TEST_ASSERT(kTest, alloc::process_held_memory.held().raw() == held);
        CRUCIBLE_TEST_ASSERT(kTest, has_memory_helper() && count_starts() == 1);
        pages::set_memory_helper(grant_setter(), MemoryHelper::off);
    });
}

// The forks of a case that waits for a moment before each one.
constexpr std::uint32_t kForksAtAMoment = kHasSanitizer ? 16 : 40;

// Forks beside two threads, and requires that the body of each child ends.  The threads run their works again and again.
// Each fork starts as soon as has_come() holds.
template <class Moment, class First, class Second, class Body>
void fork_beside(Moment const& has_come, First const& first_work, Second const& second_work,
                 Body const& body) noexcept {
    // A fork inside the first take of the process ends the child, because the allocator starts there.
    static_cast<void>(take_a_wide_span());
    core::Atomic<std::uint32_t> has_ended{0};
    auto const repeat = [&has_ended](auto const& work) noexcept {
        while (has_ended.load_acquire() == 0)
            work();
    };
    ::fixy::thread::run_joined_raw_probe(
        grant_setter(), kTest, "the threads share the helper of the process on purpose",
        ::fixy::thread::ThreadOptions{}, [&repeat, &first_work] noexcept { repeat(first_work); },
        [&repeat, &second_work] noexcept { repeat(second_work); },
        [&has_ended, &has_come, &body] noexcept {
            for (std::uint32_t fork = 0; fork < kForksAtAMoment; ++fork) {
                while (!has_come())
                    CRUCIBLE_SPIN_PAUSE;
                require_clean_child(kLongestChild, [&body] noexcept { body(); });
            }
            has_ended.store_release(1);
        })
        .expect("the host starts the three threads of the case");
}

// A fork finds a thread that has the turn, or one that waits for the end of the helper.  About one of seven forks finds
// the turn taken.
[[maybe_unused]] void forks_meet_the_turn() noexcept {
    set_helper(MemoryHelper::on, kMillisecond / 10);
    auto const stop_and_start = [] noexcept {
        pages::set_memory_helper(grant_setter(), MemoryHelper::off);
        static_cast<void>(take_a_wide_span());
        pages::set_memory_helper(grant_setter(), MemoryHelper::on);
    };
    auto const is_stopping = [] noexcept {
        return pages::detail::memory_helper_cell.thread.run() == pages::MemoryHelperRun::stops;
    };
    fork_beside(is_stopping, stop_and_start, stop_and_start, [] noexcept {
        pages::set_memory_helper(grant_setter(), MemoryHelper::on);
        use_a_helper_of_its_own();
    });
}

// A fork finds a thread inside a step of the purge, with the claim of the purger.  The thread takes the claim as the
// helper does, and then one step after the other.  One step of the helper is shorter than a fork, so a fork would hardly
// meet it.
[[maybe_unused]] void forks_meet_a_step() noexcept {
    set_helper(MemoryHelper::on, kMillisecond / 10);
    // The live span keeps the helper of the parent alive, so no thread of the parent ends at a fork.
    alloc::UnwrittenSpan const live = take_a_wide_span();
    auto const purge = [] noexcept {
        static_cast<void>(pages::with_host_chunk_purger(kTest, [](pages::HostChunkPurger& purger) noexcept {
            for (std::uint32_t step = 0; step < 1000; ++step)
                static_cast<void>(purger.step(kTest, alloc::FlipNews::heaps_too));
        }));
    };
    fork_beside([] noexcept { return pages::detail::purger_claim_cell.holder.load_acquire() != 0; }, purge,
                [] noexcept { static_cast<void>(take_a_wide_span()); }, [] noexcept { use_a_helper_of_its_own(); });
    CRUCIBLE_TEST_ASSERT(kTest, has_memory_helper() && count_starts() == 1);
}

// One after the last fork of the next case, for its thread that changes the setting.
constinit core::Atomic<std::uint32_t> has_last_fork{0};

// The first thread forks while another thread changes the setting, and no helper ever starts.  Each child counts the
// bytes of its parent, also when the fork came inside a change of the limit.  A child whose setting is automatic waits
// for a large map: a smaller take past the limit of MemoryHelper::on starts no helper, and a large one starts it.
[[maybe_unused]] void forks_meet_a_change_of_the_setting() noexcept {
    // Between 1 and 2 of 100 children come from the time between the write of the setting and its change of the start.
    // The next case makes such a child with no race.
    constexpr std::uint32_t kForks = kHasSanitizer ? 16 : 60;
    constexpr std::size_t kLiveBytes = std::size_t{4} << 20;
    constexpr std::size_t kLargeBytes = std::size_t{256} << 20;
    static_assert(kLiveBytes < pages::kHelperStartBytes.raw() && kLargeBytes >= pages::kAutomaticStartBytes.raw());
    alloc::UnwrittenSpan const live = take_a_span(kLiveBytes);
    ::fixy::thread::OwnedThread setter =
        ::fixy::thread::mint_owned_thread(grant_setter(), ::fixy::thread::ThreadOptions{}, [] noexcept {
            while (has_last_fork.load_acquire() == 0) {
                pages::set_memory_helper(grant_setter(), MemoryHelper::on);
                pages::set_memory_helper(grant_setter(), MemoryHelper::automatic);
                pages::set_memory_helper(grant_setter(), MemoryHelper::off);
                pages::set_memory_helper(grant_setter(), MemoryHelper::automatic);
            }
        }).expect("the host starts the thread that changes the setting");
    // The first start of a child takes the blocks of this thread, so the count stays the same from then on.
    require_clean_child(kLongestChild, [] noexcept {});
    std::size_t const held = alloc::process_held_memory.held().raw();
    CRUCIBLE_TEST_ASSERT(kTest, held >= kLiveBytes && held < pages::kHelperStartBytes.raw());
    std::uint32_t wrong_children = 0;
    for (std::uint32_t fork = 0; fork < kForks; ++fork) {
        fp::Child child = fp::spawn_child(kTest, [held] noexcept {
                              CRUCIBLE_TEST_ASSERT(kTest, alloc::process_held_memory.held().raw() == held);
                              CRUCIBLE_TEST_ASSERT(kTest, !has_memory_helper() && count_starts() == 0);
                              if (pages::detail::memory_helper_cell.setting.load_acquire() != MemoryHelper::automatic)
                                  return;
                              {
                                  alloc::UnwrittenSpan const small = take_a_wide_span();
                                  CRUCIBLE_TEST_ASSERT(kTest, !has_memory_helper() && "a small map started a helper");
                              }
                              alloc::UnwrittenSpan const large = take_a_span(kLargeBytes);
                              CRUCIBLE_TEST_ASSERT(kTest, has_memory_helper() && "a large map started no helper");
                              pages::set_memory_helper(grant_setter(), MemoryHelper::off);
                          }).expect("the test starts a child");
        fp::ChildReport const report =
            fp::wait_within(std::move(child), kLongestChild).expect("the test waits for its child");
        if (report.is_exit_with(0)) continue;
        if (wrong_children++ < 4) core::report(core::Sink::Err, "the child {} wrote:\n{}\n", fork, report.output());
    }
    has_last_fork.store_release(1);
    std::move(setter).join();
    if (wrong_children != 0)
        core::report(core::Sink::Err, "{} of {} children kept a wrong start\n", wrong_children, kForks);
    CRUCIBLE_TEST_ASSERT(kTest, wrong_children == 0);
}

// The same with no race: the case writes the setting alone, as the first step of set_memory_helper does, and forks
// before the second step changes the start.
[[maybe_unused]] void fork_between_the_setting_and_its_start() noexcept {
    ::fixy::thread::mint_owned_thread(grant_setter(), ::fixy::thread::ThreadOptions{}, [] noexcept {})
        .expect("the host starts a thread")
        .join();
    // The start of MemoryHelper::on waits for its limit, and the setting is automatic then.
    pages::set_memory_helper(grant_setter(), MemoryHelper::on);
    pages::detail::memory_helper_cell.setting.store_release(MemoryHelper::automatic);
    require_clean_child(kLongestChild, [] noexcept {
        static_cast<void>(take_a_wide_span());
        CRUCIBLE_TEST_ASSERT(kTest, !has_memory_helper() && count_starts() == 0 && "a small map started a helper");
    });
    // No start is there, and the setting is automatic then.
    pages::set_memory_helper(grant_setter(), MemoryHelper::off);
    pages::detail::memory_helper_cell.setting.store_release(MemoryHelper::automatic);
    require_clean_child(kLongestChild, [] noexcept {
        alloc::UnwrittenSpan const large = take_a_span(std::size_t{512} << 20);
        CRUCIBLE_TEST_ASSERT(kTest, has_memory_helper() && "a large map started no helper");
        pages::set_memory_helper(grant_setter(), MemoryHelper::off);
    });
}

// The process holds more than the limit of MemoryHelper::on, so the change to that setting starts the helper.  Other
// threads map much memory beside it, and their takes look for the start of the automatic helper.
void change_to_on_beside_large_maps_has_a_helper() noexcept {
    // Without the last look of a large map, between one of 500 and 27 of 100 changes start no helper.
    constexpr std::uint32_t kRounds = kHasSanitizer ? 200 : 1000;
    alloc::UnwrittenSpan const live = take_a_span(std::size_t{512} << 20);
    core::Atomic<std::uint32_t> has_ended{0};
    std::uint32_t lost_starts = 0;
    auto const look = [&has_ended] noexcept {
        while (has_ended.load_acquire() == 0)
            alloc::process_held_memory.look_at_large_map();
    };
    ::fixy::thread::run_joined_raw_probe(
        grant_setter(), kTest, "the threads share the helper of the process on purpose",
        ::fixy::thread::ThreadOptions{}, [&look] noexcept { look(); }, [&look] noexcept { look(); },
        [&look] noexcept { look(); }, [&look] noexcept { look(); },
        [&has_ended, &lost_starts] noexcept {
            for (std::uint32_t round = 0; round < kRounds; ++round) {
                pages::set_memory_helper(grant_setter(), MemoryHelper::off);
                pages::set_memory_helper(grant_setter(), MemoryHelper::automatic);
                pages::set_memory_helper(grant_setter(), MemoryHelper::on);
                // No take comes, so nothing but the change can start the helper.
                for (std::uint32_t waits = 0; waits < 20 && !has_memory_helper(); ++waits)
                    sleep_for_a_millisecond();
                if (!has_memory_helper()) ++lost_starts;
            }
            has_ended.store_release(1);
        })
        .expect("the host starts the threads of the case");
    pages::MemoryHelperCounts const counts = pages::memory_helper_counts();
    if (lost_starts != 0) {
        core::report(core::Sink::Err, "{} of {} changes to on started no helper, with {} starts and {} refused ones\n",
                     lost_starts, kRounds, counts.starts, counts.refused_starts);
    }
    CRUCIBLE_TEST_ASSERT(kTest, lost_starts == 0 && counts.refused_starts == 0);
}

// A child forks again, one time with a helper of its own and one time before it has one.  The child of the child gets
// a helper by the rule of the setting, and the child keeps its state.
[[maybe_unused]] void child_of_a_child_has_a_helper(MemoryHelper setting) noexcept {
    alloc::UnwrittenSpan const live = take_a_span(std::size_t{512} << 20);
    pages::set_memory_helper_decay(kTest, os::Nanoseconds{kMillisecond});
    pages::set_memory_helper(grant_setter(), MemoryHelper::off);
    auto const start_own_helper = [setting] noexcept {
        CRUCIBLE_TEST_ASSERT(kTest, !has_memory_helper() && count_starts() == 0);
        // A free span of the parent can serve the take, and only a map runs the start of the large maps.
        if (setting == MemoryHelper::automatic) alloc::process_held_memory.look_at_large_map();
        static_cast<void>(take_a_wide_span());
        CRUCIBLE_TEST_ASSERT(kTest, has_memory_helper() && count_starts() == 1);
    };
    // The base starts a thread, so the automatic helper is not the first one of the process.
    ::fixy::thread::mint_owned_thread(grant_setter(), ::fixy::thread::ThreadOptions{}, [] noexcept {})
        .expect("the host starts a thread")
        .join();
    // The change to on would start the helper here, because the process holds more than its limit.  So the parent makes
    // the change in the first child of a case with on, and it makes it here with automatic.
    if (setting == MemoryHelper::automatic) pages::set_memory_helper(grant_setter(), setting);
    auto const fork_two_times = [&start_own_helper, setting] noexcept {
        require_clean_child(kLongestChild, [&start_own_helper, setting] noexcept {
            if (setting == MemoryHelper::on) {
                pages::set_memory_helper(grant_setter(), setting);
                CRUCIBLE_TEST_ASSERT(kTest, has_memory_helper());
                require_clean_child(kLongestChild, [&start_own_helper] noexcept { start_own_helper(); });
                pages::set_memory_helper(grant_setter(), MemoryHelper::off);
                return;
            }
            require_clean_child(kLongestChild, [&start_own_helper] noexcept { start_own_helper(); });
            start_own_helper();
            require_clean_child(kLongestChild, [&start_own_helper] noexcept { start_own_helper(); });
            pages::set_memory_helper(grant_setter(), MemoryHelper::off);
            CRUCIBLE_TEST_ASSERT(kTest, !has_memory_helper());
        });
    };
    fork_two_times();
    if (setting == MemoryHelper::automatic) start_own_helper();
    fork_two_times();
}

// Three threads change the setting, take spans and look for the start of the large maps, each one in an order of its
// own.  After them, each setting does its work again: off leaves one thread, on starts the helper, and with automatic a
// large map starts it.
void settings_work_after_a_race_of_changes() noexcept {
    constexpr std::uint32_t kRaces = kHasSanitizer ? 5 : 20;
    constexpr std::uint32_t kStepsOfRace = kHasSanitizer ? 100 : 300;
    pages::set_memory_helper_decay(kTest, os::Nanoseconds{std::uint64_t{1000}});
    alloc::UnwrittenSpan const live = take_a_span(std::size_t{512} << 20);
    auto const race = [](std::uint32_t seed) noexcept {
        std::uint32_t state = seed;
        for (std::uint32_t step = 0; step < kStepsOfRace; ++step) {
            state = state * 1664525U + 1013904223U;
            switch ((state >> 16) % 6) {
                case 0:
                    pages::set_memory_helper(grant_setter(), MemoryHelper::off);
                    break;
                case 1:
                    pages::set_memory_helper(grant_setter(), MemoryHelper::on);
                    break;
                case 2:
                    pages::set_memory_helper(grant_setter(), MemoryHelper::automatic);
                    break;
                case 3:
                    static_cast<void>(take_a_wide_span());
                    break;
                default:
                    alloc::process_held_memory.look_at_large_map();
                    break;
            }
        }
    };
    for (std::uint32_t number = 0; number < kRaces; ++number) {
        ::fixy::thread::run_joined_raw_probe(
            grant_setter(), kTest, "the threads share the helper of the process on purpose",
            ::fixy::thread::ThreadOptions{}, [&race, number] noexcept { race(3 * number + 1); },
            [&race, number] noexcept { race(3 * number + 2); }, [&race, number] noexcept { race(3 * number + 3); })
            .expect("the host starts the threads of the case");
        pages::set_memory_helper(grant_setter(), MemoryHelper::off);
        CRUCIBLE_TEST_ASSERT(kTest, !has_memory_helper());
        pages::set_memory_helper(grant_setter(), MemoryHelper::on);
        CRUCIBLE_TEST_ASSERT(kTest, has_memory_helper());
        pages::set_memory_helper(grant_setter(), MemoryHelper::off);
        CRUCIBLE_TEST_ASSERT(kTest, !has_memory_helper());
        pages::set_memory_helper(grant_setter(), MemoryHelper::automatic);
        CRUCIBLE_TEST_ASSERT(kTest, !has_memory_helper());
        alloc::process_held_memory.look_at_large_map();
        CRUCIBLE_TEST_ASSERT(kTest, has_memory_helper());
    }
    CRUCIBLE_TEST_ASSERT(kTest, pages::memory_helper_counts().refused_starts == 0);
}

[[nodiscard]] ::fixy::Box<pages::HostChunkPurger> own_the_purger() noexcept {
    return pages::mint_host_chunk_purger(kTest, pages::kHostChunkDecay).expect("no helper of the case holds the claim");
}

// The purger of a pipeline lives on a thread that the child does not have.
[[maybe_unused]] void child_frees_the_purger_of_a_lost_thread() noexcept {
    set_helper(MemoryHelper::on, kMillisecond);
    core::Atomic<std::uint32_t> has_purger{0};
    core::Atomic<std::uint32_t> has_ended{0};
    ::fixy::thread::run_joined_raw_probe(
        grant_setter(), kTest, "the threads share the purger of the process on purpose",
        ::fixy::thread::ThreadOptions{},
        [&has_purger, &has_ended] noexcept {
            ::fixy::Box<pages::HostChunkPurger> const purger = own_the_purger();
            has_purger.store_release(1);
            while (has_ended.load_acquire() == 0)
                sleep_for_a_millisecond();
        },
        [&has_purger, &has_ended] noexcept {
            while (has_purger.load_acquire() == 0)
                CRUCIBLE_SPIN_PAUSE;
            require_clean_child(kLongestChild, [] noexcept { use_a_helper_of_its_own(); });
            has_ended.store_release(1);
        })
        .expect("the host starts the two threads of the case");
}

// The forking thread holds the purger, and the child has that thread.
[[maybe_unused]] void child_keeps_its_own_purger() noexcept {
    ::fixy::Box<pages::HostChunkPurger> const purger = own_the_purger();
    require_clean_child(kLongestChild, [] noexcept {
        CRUCIBLE_TEST_ASSERT(kTest, pages::mint_host_chunk_purger(kTest, pages::kHostChunkDecay).is_none());
    });
}

// The count of the threads in the directory of the process.
[[nodiscard, maybe_unused]] std::uint32_t count_threads_of_kernel() noexcept {
    std::uint32_t count = 0;
    os::for_each_entry(eff::testing::test().io, eff::testing::test().block, eff::testing::test().nondet,
                       "/proc/self/task",
                       [&count](os::DirectoryEntry const& /*thread*/) noexcept {
                           ++count;
                           return os::Visit::proceed;
                       })
        .expect("the kernel lists the threads of the process");
    return count;
}

// unshare and setns of a user namespace look at this count, so off must leave no thread in it.
void setting_off_leaves_one_thread() noexcept {
    std::uint32_t late = 0;
    for (std::uint32_t round = 0; round < kOffRounds; ++round) {
        set_helper(MemoryHelper::on, kMillisecond / 100);
        static_cast<void>(take_a_wide_span());
        pages::set_memory_helper(grant_setter(), MemoryHelper::off);
        CRUCIBLE_TEST_ASSERT(kTest, !has_memory_helper());
#if !defined(__SANITIZE_THREAD__)
        if (count_threads_of_kernel() != 1) ++late;
#endif
    }
    if (late != 0) core::report(core::Sink::Err, "the kernel counted the helper after off in {} rounds\n", late);
    CRUCIBLE_TEST_ASSERT(kTest, late == 0);
}

}  // namespace

CRUCIBLE_I_KNOW_WHAT_IM_DOING("PROBE[first-thread-exit]: the first thread ends with pthread_exit beside a raw thread, and exit() ends the process beside a step")
#include <pthread.h>
#include <stdlib.h>

namespace {

[[noreturn]] void end_the_calling_thread() noexcept { ::pthread_exit(nullptr); }
[[noreturn]] void exit_the_process() noexcept { ::exit(0); }

template <auto Body>
void* run_raw_body(void* /*argument*/) noexcept {
    Body();
    return nullptr;
}

// Starts a thread that nobody joins, because the first thread ends before it.
template <auto Body>
void start_raw_thread() noexcept {
    ::pthread_t thread{};
    CRUCIBLE_TEST_ASSERT(kTest, ::pthread_create(&thread, nullptr, &run_raw_body<Body>, nullptr) == 0);
}

}  // namespace
CRUCIBLE_END_I_KNOW_WHAT_IM_DOING

namespace {

constinit core::Atomic<std::uint32_t> may_other_end{0};

void end_after_the_first_thread() noexcept {
    while (may_other_end.load_acquire() == 0)
        sleep_for_a_millisecond();
    // The first thread is in its end now, and only that end can stop the helper.
    wait_until([] noexcept { return !has_memory_helper(); });
    static_cast<void>(take_a_wide_span());
    CRUCIBLE_TEST_ASSERT(kTest, !has_memory_helper());
}

// The first thread ends while the helper lives, and another thread is the last one of the process.  The helper
// sleeps for an hour, so it does not end by itself before the first thread.
[[noreturn, maybe_unused]] void first_thread_ends_before_another() noexcept {
    set_helper(MemoryHelper::on, 3600000 * kMillisecond);
    static_cast<void>(take_a_wide_span());
    CRUCIBLE_TEST_ASSERT(kTest, has_memory_helper());
    start_raw_thread<&end_after_the_first_thread>();
    may_other_end.store_release(1);
    end_the_calling_thread();
}

// The first thread is the last one of the program, and the helper lives.
[[noreturn, maybe_unused]] void first_thread_ends_as_the_last() noexcept {
    set_helper(MemoryHelper::on, 3600000 * kMillisecond);
    static_cast<void>(take_a_wide_span());
    CRUCIBLE_TEST_ASSERT(kTest, has_memory_helper());
    end_the_calling_thread();
}

// The process ends while the helper has the claim of the purger for a step.
[[noreturn]] void exit_beside_a_step() noexcept {
    set_helper(MemoryHelper::on, 1000);
    do {
        static_cast<void>(take_a_wide_span());
    } while (pages::detail::purger_claim_cell.holder.load_acquire() == 0);
    exit_the_process();
}

// Each case ends its helper, because ThreadSanitizer reports a thread that nobody joined.
template <class Body>
void run_case(core::TextView name, Body body) noexcept {
    require_clean_child(kLongestCase, [body] noexcept {
        body();
        pages::set_memory_helper(grant_setter(), MemoryHelper::off);
    });
    core::report(core::Sink::Out, "  {}: PASSED\n", name);
}

// A case that ends its process itself.
template <class Body>
void run_ending_case(core::TextView name, Body body) noexcept {
    require_clean_child(kLongestChild, body);
    core::report(core::Sink::Out, "  {}: PASSED\n", name);
}

}  // namespace

int main() {
#if !defined(__SANITIZE_THREAD__)
    run_case("child_starts_a_helper_of_its_own", [] noexcept { child_starts_a_helper_of_its_own(); });
    run_case("child_that_maps_nothing_has_a_helper", [] noexcept { child_that_maps_nothing_has_a_helper(); });
    run_case("child_frees_the_purger_of_a_lost_thread", [] noexcept { child_frees_the_purger_of_a_lost_thread(); });
    run_case("child_keeps_its_own_purger", [] noexcept { child_keeps_its_own_purger(); });
    run_case("forks_meet_a_step", [] noexcept { forks_meet_a_step(); });
#if !defined(__SANITIZE_ADDRESS__)
    run_case("forks_meet_the_turn", [] noexcept { forks_meet_the_turn(); });
#endif
    run_case("forks_meet_a_change_of_the_setting", [] noexcept { forks_meet_a_change_of_the_setting(); });
    run_case("fork_between_the_setting_and_its_start", [] noexcept { fork_between_the_setting_and_its_start(); });
    run_case("child_of_a_child_has_a_helper with on", [] noexcept { child_of_a_child_has_a_helper(MemoryHelper::on); });
    run_case("child_of_a_child_has_a_helper with automatic",
             [] noexcept { child_of_a_child_has_a_helper(MemoryHelper::automatic); });
    run_ending_case("first_thread_ends_before_another", [] noexcept { first_thread_ends_before_another(); });
    run_ending_case("first_thread_ends_as_the_last", [] noexcept { first_thread_ends_as_the_last(); });
#endif
    run_case("setting_off_leaves_one_thread", [] noexcept { setting_off_leaves_one_thread(); });
    for (std::uint32_t round = 0; round < kExitRounds; ++round)
        require_clean_child(kLongestChild, [] noexcept { exit_beside_a_step(); });
    run_case("change_to_on_beside_large_maps_has_a_helper",
             [] noexcept { change_to_on_beside_large_maps_has_a_helper(); });
    run_case("settings_work_after_a_race_of_changes", [] noexcept { settings_work_after_a_race_of_changes(); });
    ::fixy::check::pass(kTest, "test_memory_helper_life: PASSED\n");
    return 0;
}
