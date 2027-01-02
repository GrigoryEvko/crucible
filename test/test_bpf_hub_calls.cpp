// The sense hub counts each system call of its lists in each form of its programs.
//
//   1. A window over a known number of calls of each number holds that number.
//   2. A call that a filter refuses never runs, and no form counts it.
//   3. A call that began before the load can end inside of a window.  The range of the window
//      holds it.
//   4. Each wait counts when more threads wait at one time than the hub can time.
//   5. The calls of a thread count in the row of its CPU.
//   6. The gauge of the descriptors holds the ones that a counted call opened.
//
// test_bpf_watched_process holds the hub to the events of its own process, and
// test_bpf_load_prepare holds the lists of the calls to the programs of the object.
//
// The load needs CAP_BPF, CAP_PERFMON and CAP_DAC_READ_SEARCH.  A process without
// them ends with the exit code of a skip (skipped_test.h).

#include <crucible/perf/SenseHub.h>
#include <crucible/perf/detail/BpfHub.h>
#include <fixy/Core.h>
#include <fixy/Ctx.h>
#include <fixy/check/Check.h>
#include <fixy/os/Futex.h>
#include <fixy/os/OwnedThread.h>
#include <fixy/os/Sched.h>
#include <fixy/os/Time.h>
#include <foundation/effects/Effect.h>

#include "counted_calls.h"
#include "filtered_call.h"
#include "perf_capabilities.h"
#include "sense_hub_rig.h"

#include <cstdint>
#include <utility>

namespace {

using crucible::perf::CountRange;
using crucible::perf::HubGroup;
using crucible::perf::HubWindow;
using crucible::perf::Idx;
using crucible::perf::SenseHub;
using crucible::perf::SystemCallForm;
using crucible::perf::detail::LoadFacts;
using crucible::test::count_over;
using crucible::test::kMostEventsOfAWait;
using crucible::test::kTest;
using crucible::test::Made;
using crucible::test::skipped_of;
using crucible::test::SocketPair;

// A connected pair.  A refused one ends the test.
[[nodiscard]] SocketPair open_connected_pair() noexcept {
    SocketPair const pair = crucible::test::open_a_pair();
    CRUCIBLE_TEST_ASSERT(kTest, pair.sender >= 0 && pair.receiver >= 0);
    return pair;
}

// What one turn of make_a_turn_of_calls adds to a counter, and the group of the counter.
struct TurnCount final {
    Idx counter = crucible::perf::NUM_COUNTERS;
    HubGroup group = HubGroup::file_io;
    std::uint64_t made = 0;
};
constexpr ::fixy::FixedArray<TurnCount, 9> kTurnCounts{
    TurnCount{crucible::perf::MEM_MMAP_COUNT, HubGroup::address_space, 1},
    TurnCount{crucible::perf::MEM_MUNMAP_COUNT, HubGroup::address_space, 2},
    TurnCount{crucible::perf::MEM_BRK_CALLS, HubGroup::address_space, 1},
    TurnCount{crucible::perf::IO_WRITE_OPS, HubGroup::file_io, 2},
    TurnCount{crucible::perf::IO_WRITE_BYTES, HubGroup::file_io, 8},
    TurnCount{crucible::perf::IO_READ_OPS, HubGroup::file_io, 2},
    TurnCount{crucible::perf::IO_READ_BYTES, HubGroup::file_io, 8},
    TurnCount{crucible::perf::NET_TX_BYTES, HubGroup::socket_io, 8},
    TurnCount{crucible::perf::NET_RX_BYTES, HubGroup::socket_io, 8},
};

// Each form adds the same number for each call of its lists.  A munmap that runs and fails
// counts, and a brk that moves nothing counts too.  With no skipped run the count is the
// number of the calls, and else the range holds it.
void test_a_hub_counts_each_call(SenseHub const& hub) noexcept {
    constexpr std::uint64_t kTurns = 500;
    HubWindow const window = count_over(hub, []() noexcept {
        SocketPair const pair = open_connected_pair();
        for (std::uint64_t turn = 0; turn < kTurns; ++turn)
            CRUCIBLE_TEST_ASSERT(kTest, crucible::test::make_a_turn_of_calls(pair));
        CRUCIBLE_TEST_ASSERT(kTest, crucible::test::close_the_pair(pair));
    });
    for (TurnCount const& row : kTurnCounts) {
        std::uint64_t const made = row.made * kTurns;
        std::uint64_t const counted = window.growth[row.counter];
        CountRange const range = window.range_of(row.counter);
        ::fixy::report(::fixy::Sink::Out, "  the counter {}: made {}, counted {}, range {} to {}\n",
                       std::uint32_t{row.counter}, made, counted, range.low, range.high);
        // The heap of the test can map a page too.
        CRUCIBLE_TEST_ASSERT(kTest, range.low <= made + kMostEventsOfAWait && range.high >= made);
        CRUCIBLE_TEST_ASSERT(kTest, skipped_of(window.skipped, row.group) != 0 || counted >= made);
    }
}

// A call that a filter refuses never runs, so no form counts it.  The kernel fires the exit
// tracepoint for such a call and no enter tracepoint, and it calls no function.  The filter
// lives in a thread of its own.
void test_a_refused_call_does_not_count(SenseHub const& hub) noexcept {
    constexpr std::uint64_t kRefused = 1000;
    static constinit ::fixy::Atomic<bool> has_filter{false};
    has_filter.store_release(false);
    HubWindow const window = count_over(hub, []() noexcept {
        ::fixy::BgLoadCtx const background{::foundation::effects::testing::bg()};
        ::fixy::thread::mint_owned_thread(
            background, ::fixy::thread::ThreadOptions{},
            []() noexcept {
                using crucible::test::CallArgument;
                using crucible::test::FilteredSyscall;
                auto const refusal = ::fixy::some(::foundation::os::Errno::eperm);
                bool const is_filtered =
                    crucible::test::filter_call({.call = FilteredSyscall::munmap,
                                                 .argument = CallArgument::second,
                                                 .value = crucible::test::kRefusedBytes,
                                                 .error = refusal})
                    && crucible::test::filter_call(
                        {.call = FilteredSyscall::brk, .value = crucible::test::kRefusedPlace, .error = refusal});
                if (!is_filtered) return;
                CRUCIBLE_TEST_ASSERT(kTest, crucible::test::make_refused_calls(kRefused));
                has_filter.store_release(true);
            })
            .expect("the thread starts")
            .join();
    });
    if (!has_filter.load_acquire()) {
        ::fixy::report(::fixy::Sink::Out, "  the host refuses a filter, so the test makes no refused call\n");
        return;
    }
    crucible::test::expect_made("refused munmaps", hub, window,
                                Made{crucible::perf::MEM_MUNMAP_COUNT, 0, kMostEventsOfAWait});
    crucible::test::expect_made("refused brks", hub, window,
                                Made{crucible::perf::MEM_BRK_CALLS, 0, kMostEventsOfAWait});
}

constexpr auto kNondet = ::foundation::effects::extract_bare_from_ctx<::foundation::effects::Effect::Nondet>(kTest);
constexpr auto kWaitSlot = ::fixy::index<std::size_t{crucible::perf::FUTEX_WAIT_COUNT}>();

// The word of the futex waits in row of hub.
[[nodiscard]] std::uint64_t read_waits_of_row(SenseHub const& hub, crucible::perf::CounterRow row) noexcept {
    auto const place = crucible::perf::row_place_of(kWaitSlot).expect("each row has a word for the futex waits");
    for (auto const words : hub.row_words_view(row, kNondet))
        return words.load_acquire(place);
    ::fixy::fatal("the mapping of a hub holds each row");
}

// The word of the futex waits that all CPUs share.
[[nodiscard]] std::uint64_t read_shared_waits(SenseHub const& hub) noexcept {
    for (auto const words : hub.shared_words_view(kNondet))
        return words.load_acquire(kWaitSlot);
    ::fixy::fatal("the mapping of a hub holds the shared words");
}

// A read of one counter gives the value that the counter has in a whole read.  Each counter of
// a row only grows, so the value lies between the ones of two whole reads around it.  No other
// thread of the test opens a descriptor, so the gauge of them stands still.
void test_a_read_of_one_counter(SenseHub const& hub) noexcept {
    std::size_t seen = 0;
    for (auto const slot : ::fixy::IndexRange<crucible::perf::NUM_COUNTERS>{}) {
        for (Idx const counter : ::fixy::enum_from<Idx>(static_cast<std::uint32_t>(slot.raw()))) {
            bool const is_known = crucible::perf::row_place_of(slot).is_some() || counter == crucible::perf::FD_CURRENT;
            if (!is_known) continue;
            std::uint64_t const before = hub.read(kNondet)[counter];
            std::uint64_t const alone = hub.read_counter(counter, kNondet);
            std::uint64_t const after = hub.read(kNondet)[counter];
            CRUCIBLE_TEST_ASSERT(kTest, before <= alone && alone <= after);
            ++seen;
        }
    }
    CRUCIBLE_TEST_ASSERT(kTest, seen > crucible::perf::kRowWords / 2);
    CRUCIBLE_TEST_ASSERT(kTest, hub.read_counter(crucible::perf::IO_READ_OPS, kNondet) != 0);
    CRUCIBLE_TEST_ASSERT(kTest, hub.read_counter(crucible::perf::NUM_COUNTERS, kNondet) == 0);
}

// The gauge of the descriptors holds the ones that a counted call opened and that are still
// open.  The ends of a socketpair come from a call that the hub does not count, so their
// closes take nothing from it, and neither does a close that fails.  A skipped run leaves the
// gauge at most one off.
void test_a_lone_close_takes_nothing(SenseHub const& hub) noexcept {
    constexpr std::uint64_t kPairs = 100;
    ::fixy::FixedArray<int, 16> files{};
    std::uint64_t const before = hub.read(kNondet)[crucible::perf::FD_CURRENT];
    HubWindow const opened = count_over(hub, [&files]() noexcept {
        for (auto const at : files.indices()) {
            files.set(at, at.raw() % 2 == 0 ? crucible::test::open_by_openat() : crucible::test::open_by_openat2());
            CRUCIBLE_TEST_ASSERT(kTest, files.at(at) >= 0);
        }
    });
    crucible::test::expect_made("opened files", hub, opened,
                                Made{crucible::perf::FD_OPEN_OPS, files.size(), files.size()});
    HubWindow const alone = count_over(hub, []() noexcept {
        for (std::uint64_t pair = 0; pair < kPairs; ++pair)
            CRUCIBLE_TEST_ASSERT(kTest, crucible::test::close_the_pair(open_connected_pair()));
        CRUCIBLE_TEST_ASSERT(kTest, !crucible::test::close_one(-1));
    });
    HubWindow const closed = count_over(hub, [&files]() noexcept {
        for (int const file : files)
            CRUCIBLE_TEST_ASSERT(kTest, crucible::test::close_one(file));
    });
    std::uint64_t const skipped = skipped_of(closed.skipped_since_load, HubGroup::descriptors);
    std::uint64_t const while_open = alone.end[crucible::perf::FD_CURRENT];
    std::uint64_t const at_the_end = closed.end[crucible::perf::FD_CURRENT];
    ::fixy::report(::fixy::Sink::Out, "  {} open files after {} lone closes, from {} to {}, with {} skipped\n",
                   while_open, 2 * kPairs, before, at_the_end, skipped);
    CRUCIBLE_TEST_ASSERT(kTest, while_open + skipped >= before + files.size()
                                    && while_open <= before + files.size() + skipped);
    CRUCIBLE_TEST_ASSERT(kTest, at_the_end + skipped >= before && at_the_end <= before + skipped);
}

// The calls of a thread count in the row of its CPU, and none of them in the word that all
// CPUs share.  A window sums that row.  A run that the kernel skipped counts in no row.  The
// thread runs on the last CPU of the process, so a read that leaves out the last row fails.
void test_a_cpu_counts_in_its_row(SenseHub const& hub) noexcept {
    constexpr std::uint64_t kWaits = 1000;
    ::fixy::BgLoadCtx const background{::foundation::effects::testing::bg()};
    ::fixy::CpuIndex const cpu =
        ::fixy::sched::read_affinity(background,
                                     ::fixy::mint_grant_key<::fixy::atom::syscall::SyscallId::sched_getaffinity>(kTest))
            .expect("the kernel gives the CPUs of the thread")
            .last()
            .expect("a thread has a CPU");
    crucible::perf::CounterRow const row = crucible::perf::counter_row_of(cpu);
    std::uint64_t const before = read_waits_of_row(hub, row);
    ::fixy::thread::ThreadOptions options{};
    options.affinity = ::foundation::algebra::lattices::mask_of_cpu(cpu).expect("the CPU has a mask");
    HubWindow const window = count_over(hub, [&background, &options]() noexcept {
        CRUCIBLE_TEST_ASSERT(kTest, ::fixy::thread::run_joined(background, options, []() noexcept {
                                        // The word holds no 1, so the kernel ends each wait at once.
                                        ::fixy::futex::FutexWord word{0};
                                        for (std::uint64_t made = 0; made < kWaits; ++made)
                                            CRUCIBLE_TEST_ASSERT(kTest, ::fixy::futex::wait(kTest, word, 1).is_ok());
                                    }).is_ok());
    });
    std::uint64_t const grown = read_waits_of_row(hub, row) - before;
    std::uint64_t const shared = read_shared_waits(hub);
    std::uint64_t const skipped = skipped_of(window.skipped, HubGroup::futexes);
    ::fixy::report(::fixy::Sink::Out, "  the row of CPU {} got {} of {} waits, the shared word {}, with {} skipped\n",
                   cpu.raw(), grown, kWaits, shared, skipped);
    CRUCIBLE_TEST_ASSERT(kTest, grown + skipped >= kWaits && shared == 0);
    CRUCIBLE_TEST_ASSERT(kTest, window.growth[crucible::perf::FUTEX_WAIT_COUNT] + skipped >= kWaits);
}

// The gate of the waiting threads, the counts of the threads that arrived at their call and
// that left it, and the words that let the threads end.  The body of a thread borrows nothing
// from the frame of its start.
constinit ::fixy::futex::FutexWord is_gate_open{0};
constinit ::fixy::futex::FutexWord waiters_arrived{0};
constinit ::fixy::futex::FutexWord waiters_left{0};
constinit ::fixy::Atomic<bool> may_waiters_end{false};
constinit ::fixy::Atomic<bool> may_spinner_end{false};

// Sleeps for a short time.
void pause() noexcept {
    CRUCIBLE_TEST_ASSERT(kTest, ::fixy::time::mint_bounded_sleep<50000>(kTest).sleep_for(50000).is_ok());
}

// Closes the gate and takes the words back to the start of a test.  Each thread of an earlier
// test ended with that test.
void reset_the_gate() noexcept {
    is_gate_open.store_release(0);
    waiters_arrived.store_release(0);
    waiters_left.store_release(0);
    may_waiters_end.store_release(false);
}

// Sleeps until count holds waiters.
void sleep_until(::fixy::futex::FutexWord const& count, std::uint32_t waiters) noexcept {
    while (count.load_acquire() != waiters)
        pause();
}

// Sleeps for the time that threads take from their arrival into their calls.
void sleep_until_the_calls() noexcept {
    for (int turn = 0; turn < 100; ++turn)
        pause();
}

// Opens the gate for the threads that wait at it.
void open_the_gate() noexcept {
    is_gate_open.store_release(1);
    CRUCIBLE_TEST_ASSERT(kTest, ::fixy::futex::wake_all(kTest, is_gate_open).is_ok());
}

// Each wait counts when more threads wait at one time than the map of the starts holds,
// which is 1024.  The time of a wait with no start is unknown, and the window says so.
void test_counts_more_waits_than_starts(SenseHub const& hub) noexcept {
    constexpr std::uint32_t kWaiters = 1100;
    ::fixy::BgLoadCtx const background{::foundation::effects::testing::bg()};
    reset_the_gate();
    ::fixy::SegmentList<::fixy::thread::OwnedThread> threads{};
    for (std::uint32_t made = 0; made < kWaiters; ++made) {
        threads.append(kTest.cap().alloc,
                       ::fixy::thread::mint_owned_thread(background, ::fixy::thread::ThreadOptions{}, []() noexcept {
                           static_cast<void>(waiters_arrived.fetch_add_acq_rel(1));
                           do {
                               static_cast<void>(::fixy::futex::wait(kTest, is_gate_open, 0));
                           } while (is_gate_open.load_acquire() == 0);
                           static_cast<void>(waiters_left.fetch_add_acq_rel(1));
                           // The end of a thread can wait on a lock of the C library.
                           constexpr std::uint64_t kPause = 20000000;
                           while (!may_waiters_end.load_acquire())
                               static_cast<void>(::fixy::time::mint_bounded_sleep<kPause>(kTest).sleep_for(kPause));
                       }).expect("the thread starts"));
    }
    sleep_until(waiters_arrived, kWaiters);
    sleep_until_the_calls();
    HubWindow const window = count_over(hub, []() noexcept {
        open_the_gate();
        sleep_until(waiters_left, kWaiters);
    });
    may_waiters_end.store_release(true);
    // Each thread makes one call, and it ends inside of the window.
    crucible::test::expect_made("waits of many threads", hub, window,
                                Made{crucible::perf::FUTEX_WAIT_COUNT, kWaiters, kWaiters});
    std::uint64_t const dropped = window.growth[crucible::perf::FUTEX_DROPS];
    bool const is_time_known = window.range_of(crucible::perf::FUTEX_WAIT_NS).is_exact();
    ::fixy::report(::fixy::Sink::Out, "  {} waits had no start\n", dropped);
    CRUCIBLE_TEST_ASSERT(kTest, dropped == 0 || !is_time_known);
}

// A thread that arrives at one call, makes it, and stays until the end of the test.  The end
// of a thread can wait on a lock of the C library, so it comes after the window.
template <class Call>
[[nodiscard]] ::fixy::thread::OwnedThread start_a_waiter(Call call) noexcept {
    ::fixy::BgLoadCtx const background{::foundation::effects::testing::bg()};
    return ::fixy::thread::mint_owned_thread(background, ::fixy::thread::ThreadOptions{},
                                             [call]() noexcept {
                                                 static_cast<void>(waiters_arrived.fetch_add_acq_rel(1));
                                                 call();
                                                 static_cast<void>(waiters_left.fetch_add_acq_rel(1));
                                                 while (!may_waiters_end.load_acquire())
                                                     pause();
                                             })
        .expect("the thread starts");
}

// A call that began before the load can end in a window.  The tracepoints count it.  No
// program of a traced or a probed function runs at its exit, so the range of its group is
// wider by one, in each window of the hub.  A thread that runs all the time widens each group
// of the system calls, because the kernel does not tell its call.
//
// Three threads wait in a read, in a receive and in a futex wait while the hub loads, and a
// fourth one spins.  A thread between its arrival and its call runs, so it widens the range
// too.
void test_a_window_holds_the_calls_from_before_the_load(LoadFacts const& facts, SystemCallForm form) noexcept {
    reset_the_gate();
    may_spinner_end.store_release(false);
    SocketPair const read_pair = open_connected_pair();
    SocketPair const receive_pair = open_connected_pair();
    ::fixy::thread::OwnedThread const reader = start_a_waiter([receiver = read_pair.receiver]() noexcept {
        CRUCIBLE_TEST_ASSERT(kTest, crucible::test::read_four_bytes(receiver));
    });
    ::fixy::thread::OwnedThread const taker = start_a_waiter([receiver = receive_pair.receiver]() noexcept {
        CRUCIBLE_TEST_ASSERT(kTest, crucible::test::receive_four_bytes(receiver));
    });
    ::fixy::thread::OwnedThread const waiter =
        start_a_waiter([]() noexcept { static_cast<void>(::fixy::futex::wait(kTest, is_gate_open, 0)); });
    ::fixy::BgLoadCtx const background{::foundation::effects::testing::bg()};
    ::fixy::thread::OwnedThread const spinner =
        ::fixy::thread::mint_owned_thread(background, ::fixy::thread::ThreadOptions{}, []() noexcept {
            while (!may_spinner_end.load_acquire())
                CRUCIBLE_SPIN_PAUSE;
        }).expect("the thread starts");
    sleep_until(waiters_arrived, 3);
    sleep_until_the_calls();

    SenseHub const hub = crucible::test::load_hub(facts, form);
    may_spinner_end.store_release(true);
    HubWindow const window = count_over(hub, [&read_pair, &receive_pair]() noexcept {
        CRUCIBLE_TEST_ASSERT(kTest, crucible::test::send_four_bytes(read_pair.sender));
        CRUCIBLE_TEST_ASSERT(kTest, crucible::test::send_four_bytes(receive_pair.sender));
        open_the_gate();
        sleep_until(waiters_left, 3);
    });
    HubWindow const later = count_over(hub, []() noexcept {});
    may_waiters_end.store_release(true);

    for (Made const made : ::fixy::FixedArray<Made, 3>{Made{crucible::perf::IO_READ_OPS, 1, 1},
                                                       Made{crucible::perf::FUTEX_WAIT_COUNT, 1, 1},
                                                       Made{crucible::perf::NET_RX_BYTES, 4, 4}}) {
        CountRange const range = window.range_of(made.counter);
        ::fixy::report(::fixy::Sink::Out, "  from before the load, counter {}: made {}, range {} to {}\n",
                       std::uint32_t{made.counter}, made.low, range.low, range.high);
        CRUCIBLE_TEST_ASSERT(kTest, range.low <= made.high && range.high >= made.low);
    }
    CRUCIBLE_TEST_ASSERT(kTest, !window.range_of(crucible::perf::FUTEX_WAIT_NS).is_exact());
    if (form != SystemCallForm::tracepoints) {
        for (HubWindow const& each : ::fixy::FixedArray<HubWindow, 2>{window, later}) {
            CRUCIBLE_TEST_ASSERT(kTest, skipped_of(each.skipped, HubGroup::file_io) >= 2
                                            && skipped_of(each.skipped, HubGroup::socket_io) >= 2
                                            && skipped_of(each.skipped, HubGroup::futexes) >= 2
                                            && skipped_of(each.skipped, HubGroup::threads) >= 1);
        }
    }
    CRUCIBLE_TEST_ASSERT(kTest,
                         crucible::test::close_the_pair(read_pair) && crucible::test::close_the_pair(receive_pair));
}

}  // namespace

int main() {
    ::fixy::report(::fixy::Sink::Out, "test_bpf_hub_calls:\n");
    if (!crucible::test::can_load_bpf()) {
        ::fixy::report(::fixy::Sink::Out, "[skipped] the process lacks the rights of the load\n");
        return crucible::test::kSkippedExit;
    }
    crucible::perf::detail::with_load_facts(crucible::test::grant_startup(), [](LoadFacts const& facts) noexcept {
        for (SystemCallForm const form : ::fixy::FixedArray<SystemCallForm, 3>{
                 SystemCallForm::tracepoints, SystemCallForm::traced_functions, SystemCallForm::probed_functions}) {
            if (!crucible::test::has_form(facts, form)) continue;
            test_a_window_holds_the_calls_from_before_the_load(facts, form);
            SenseHub const hub = crucible::test::load_hub(facts, form);
            test_a_hub_counts_each_call(hub);
            test_a_refused_call_does_not_count(hub);
            test_counts_more_waits_than_starts(hub);
            test_a_cpu_counts_in_its_row(hub);
            test_a_read_of_one_counter(hub);
            test_a_lone_close_takes_nothing(hub);
        }
    });
    ::fixy::check::pass(kTest, "test_bpf_hub_calls: all PASSED\n");
    return 0;
}
