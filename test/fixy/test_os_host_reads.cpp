// Tests of the readers of the facts of a host of fixy/os/HostReads.h.
//
// The parses: crafted texts give the clocksources with an unknown name, the
// cpuidle driver and governor, the steal of a line of a CPU and no steal of
// each other line, the columns of the header of /proc/interrupts, the counts
// of the lines LOC and arch_timer and the break of a short row and of a bad
// count, the schedstat of a thread, and the nanoseconds of the ticks of
// procfs with no wrap.  The live reads: each reader gives a result on this
// host, and the facts agree with each other, such as a current clocksource
// that the kernel offers and a steal for each CPU of the timer columns.

#include <fixy/Core.h>
#include <fixy/Ctx.h>
#include <fixy/check/Check.h>
#include <fixy/os/HostReads.h>
#include <foundation/algebra/lattices/AffinityLattice.h>
#include <foundation/core/Array.h>
#include <foundation/effects/Effect.h>

#include <cstddef>
#include <cstdint>

namespace {

constexpr ::fixy::TestRunnerCtx kTest{::foundation::effects::testing::test()};

namespace host = ::fixy::os;
using ::fixy::TextView;

// The CPU of number.
[[nodiscard]] host::CpuIndex cpu_of(std::uint32_t number) noexcept { return host::CpuIndex{number}; }

// The columns 0, 1 and 3 of a header.
[[nodiscard]] ::fixy::HeapArray<host::CpuIndex> three_columns() noexcept {
    return host::interrupt_columns_of_line(kTest.cap().alloc, TextView{"           CPU0       CPU1       CPU3"})
        .expect("the header names three CPUs");
}

// A name of each clocksource gives it, and an unknown name gives none.  The
// texts of sysfs give the current clocksource and the offered ones, and count
// an unknown name.
void test_parses_the_clocksources() {
    CRUCIBLE_TEST_ASSERT(kTest,
                         host::kernel_clock_of_name(TextView{"kvm-clock"}).is_some_and([](host::KernelClock clock) {
                             return clock == host::KernelClock::kvm_clock;
                         }));
    CRUCIBLE_TEST_ASSERT(kTest, host::kernel_clock_of_name(TextView{"tsc"}).is_some_and([](host::KernelClock clock) {
        return clock == host::KernelClock::tsc;
    }));
    CRUCIBLE_TEST_ASSERT(kTest, host::kernel_clock_of_name(TextView{"sundial"}).is_none());
    host::TimekeepingFacts const facts =
        host::timekeeping_of_texts(TextView{"tsc\n"}, TextView{"tsc kvm-clock acpi_pm sundial \n"});
    CRUCIBLE_TEST_ASSERT(
        kTest, facts.current.is_some_and([](host::KernelClock clock) { return clock == host::KernelClock::tsc; }));
    CRUCIBLE_TEST_ASSERT(kTest, facts.available.test(host::KernelClock::tsc)
                                    && facts.available.test(host::KernelClock::kvm_clock)
                                    && facts.available.test(host::KernelClock::acpi_pm)
                                    && !facts.available.test(host::KernelClock::hpet));
    CRUCIBLE_TEST_ASSERT(kTest, facts.unknown_available.raw() == 1);
    host::TimekeepingFacts const empty = host::timekeeping_of_texts(TextView{}, TextView{});
    CRUCIBLE_TEST_ASSERT(kTest,
                         empty.current.is_none() && empty.available.none() && empty.unknown_available.raw() == 0);
    ::fixy::check::pass(kTest, "the clocksources parse, with an unknown name counted\n");
}

// The driver "none" is the driver absent, and an unknown driver or governor
// gives none.
void test_parses_the_idle_names() {
    CRUCIBLE_TEST_ASSERT(kTest, host::idle_driver_of_name(TextView{"none"}).is_some_and([](host::IdleDriver driver) {
        return driver == host::IdleDriver::absent;
    }));
    CRUCIBLE_TEST_ASSERT(kTest,
                         host::idle_driver_of_name(TextView{"intel_idle"}).is_some_and([](host::IdleDriver driver) {
                             return driver == host::IdleDriver::intel_idle;
                         }));
    CRUCIBLE_TEST_ASSERT(kTest, host::idle_driver_of_name(TextView{"cpu_nap"}).is_none());
    CRUCIBLE_TEST_ASSERT(kTest,
                         host::idle_governor_of_name(TextView{"teo"}).is_some_and([](host::IdleGovernor governor) {
                             return governor == host::IdleGovernor::teo;
                         }));
    CRUCIBLE_TEST_ASSERT(kTest, host::idle_governor_of_name(TextView{"oracle"}).is_none());
    ::fixy::check::pass(kTest, "the idle driver and governor parse, and an unknown name gives none\n");
}

// The steal is the eighth count of a line of a CPU.  The line of each CPU
// together, a short line, a line with a word that is no number, a CPU past
// the capacity and each other line give none.
void test_parses_the_steal_of_a_line() {
    CRUCIBLE_TEST_ASSERT(kTest, host::cpu_steal_of_line(TextView{"cpu3 10 20 30 40 50 60 70 88 0 0"})
                                    .is_some_and([](host::CpuSteal const& steal) {
                                        return steal.cpu.raw() == 3 && steal.steal.raw() == 88;
                                    }));
    CRUCIBLE_TEST_ASSERT(kTest, host::cpu_steal_of_line(TextView{"cpu  1 2 3 4 5 6 7 8 9 10"}).is_none());
    CRUCIBLE_TEST_ASSERT(kTest, host::cpu_steal_of_line(TextView{"cpu4 1 2 3"}).is_none());
    CRUCIBLE_TEST_ASSERT(kTest, host::cpu_steal_of_line(TextView{"cpu5 1 x 3 4 5 6 7 8"}).is_none());
    CRUCIBLE_TEST_ASSERT(kTest, host::cpu_steal_of_line(TextView{"cpu2000 1 2 3 4 5 6 7 8"}).is_none());
    CRUCIBLE_TEST_ASSERT(kTest, host::cpu_steal_of_line(TextView{"intr 1 2 3 4 5 6 7 8"}).is_none());
    ::fixy::check::pass(kTest, "the steal of a line of a CPU parses, and each other line gives none\n");
}

// The steal share of a line: the eighth count over the sum of the eight, in
// thousandths.  The one parse of /proc/stat gives the line of each CPU
// together and the line of one CPU, with counts after the eight.  Seven
// counts, a word that is no number and a count past 2^64 give no times, and a
// sum of zero or past 2^64 gives no share.
void test_parses_the_times_and_the_steal_share_of_a_line() {
    auto const share_of = [](TextView line) noexcept {
        return host::cpu_times_of_line(line).and_then(
            [](host::CpuTimes times) noexcept { return host::steal_share_of(times); });
    };
    CRUCIBLE_TEST_ASSERT(kTest, host::cpu_times_of_line(TextView{"cpu  100 0 100 600 0 0 0 200 0 0"})
                                    .is_some_and([](host::CpuTimes const& times) noexcept {
                                        return times.owner == host::CpuTimesOwner::all_cpus
                                            && times.count_at(host::cpu_time_column::idle).raw() == 600
                                            && times.count_at(host::cpu_time_column::steal).raw() == 200;
                                    }));
    CRUCIBLE_TEST_ASSERT(
        kTest, share_of(TextView{"cpu  100 0 100 600 0 0 0 200 0 0"})
                   .is_some_and([](::foundation::os::StealShare share) noexcept { return share.raw() == 200; }));
    CRUCIBLE_TEST_ASSERT(
        kTest, share_of(TextView{"cpu  1 0 0 0 0 0 0 0"}).is_some_and([](::foundation::os::StealShare share) noexcept {
            return share.raw() == 0;
        }));
    CRUCIBLE_TEST_ASSERT(
        kTest,
        host::cpu_times_of_line(TextView{"cpu0 1 1 1 1 1 1 1 1"}).is_some_and([](host::CpuTimes const& times) noexcept {
            return times.owner == host::CpuTimesOwner::one_cpu && times.cpu.raw() == 0;
        }));
    CRUCIBLE_TEST_ASSERT(kTest, host::cpu_times_of_line(TextView{"cpu  0 0 0 0 0 0 0"}).is_none());
    CRUCIBLE_TEST_ASSERT(kTest, host::cpu_times_of_line(TextView{"cpu  1 1 x 1 1 1 1 1"}).is_none());
    CRUCIBLE_TEST_ASSERT(kTest, host::cpu_times_of_line(TextView{"cpu  99999999999999999999 1 1 1 1 1 1 1"}).is_none());
    CRUCIBLE_TEST_ASSERT(kTest, share_of(TextView{"cpu  0 0 0 0 0 0 0 0"}).is_none());
    CRUCIBLE_TEST_ASSERT(kTest, share_of(TextView{"cpu  18446744073709551615 1 0 0 0 0 0 0"}).is_none());
    ::fixy::check::pass(kTest, "the times and the steal share of a line of /proc/stat parse\n");
}

// The header names the CPU of each column, with a gap for an offline CPU.  A
// word that names no CPU and an empty line give none.
void test_parses_the_interrupt_columns() {
    ::fixy::HeapArray<host::CpuIndex> const columns = three_columns();
    CRUCIBLE_TEST_ASSERT(kTest, columns.size() == 3);
    std::uint32_t column = 0;
    for (host::CpuIndex const cpu : columns.view()) {
        std::uint32_t const expected = column == 2 ? 3U : column;
        CRUCIBLE_TEST_ASSERT(kTest, cpu.raw() == expected);
        ++column;
    }
    CRUCIBLE_TEST_ASSERT(kTest, host::interrupt_columns_of_line(kTest.cap().alloc, TextView{"  CPU0 junk"}).is_none());
    CRUCIBLE_TEST_ASSERT(kTest, host::interrupt_columns_of_line(kTest.cap().alloc, TextView{""}).is_none());
    ::fixy::check::pass(kTest, "the columns of the header of the interrupts parse\n");
}

// The counts of the timer line wanted, for the CPUs of the columns, and none
// for each other line.
[[nodiscard]] bool gives_counts(TextView line, host::TimerLine wanted, std::uint64_t first,
                                std::uint64_t last) noexcept {
    ::fixy::HeapArray<host::CpuIndex> const columns = three_columns();
    return host::timer_counts_of_line(kTest.cap().alloc, line, columns.view(), wanted)
        .match(
            [first, last](::fixy::Option<::fixy::HeapArray<host::CpuTimerCount>> found) noexcept {
                return static_cast<::fixy::Option<::fixy::HeapArray<host::CpuTimerCount>>&&>(found).match(
                    [first, last](::fixy::HeapArray<host::CpuTimerCount> counts) noexcept {
                        bool is_right = counts.size() == 3;
                        std::size_t position = 0;
                        for (host::CpuTimerCount const count : counts.view()) {
                            if (position == 0) is_right = is_right && count.count.raw() == first;
                            if (position == 2) is_right = is_right && count.count.raw() == last && count.cpu.raw() == 3;
                            ++position;
                        }
                        return is_right;
                    },
                    []() noexcept { return false; });
            },
            [](host::TimerLineBreak) noexcept { return false; });
}

// The line of each timer line wanted that is not the timer line, or the break
// of a timer line.
[[nodiscard]] bool is_other_line(TextView line, host::TimerLine wanted) noexcept {
    ::fixy::HeapArray<host::CpuIndex> const columns = three_columns();
    return host::timer_counts_of_line(kTest.cap().alloc, line, columns.view(), wanted)
        .match([](::fixy::Option<::fixy::HeapArray<host::CpuTimerCount>> found) noexcept { return found.is_none(); },
               [](host::TimerLineBreak) noexcept { return false; });
}
[[nodiscard]] bool breaks_as(TextView line, host::TimerLineBreak expected) noexcept {
    ::fixy::HeapArray<host::CpuIndex> const columns = three_columns();
    return host::timer_counts_of_line(kTest.cap().alloc, line, columns.view(), host::TimerLine::local_timer)
        .match([](::fixy::Option<::fixy::HeapArray<host::CpuTimerCount>>) noexcept { return false; },
               [expected](host::TimerLineBreak given) noexcept { return given == expected; });
}

// The line LOC of x86_64 and the line arch_timer of aarch64 give the counts
// of each column, each only for its kind.  Another line gives none, and a
// short row and a bad count give their breaks.
void test_parses_the_timer_lines() {
    TextView const loc{" LOC:        100        200        300   Local timer interrupts"};
    TextView const arch{" 11:          5          6          7     GICv3  27 Level     arch_timer"};
    CRUCIBLE_TEST_ASSERT(kTest, gives_counts(loc, host::TimerLine::local_timer, 100, 300));
    CRUCIBLE_TEST_ASSERT(kTest, gives_counts(arch, host::TimerLine::arch_timer, 5, 7));
    CRUCIBLE_TEST_ASSERT(kTest, is_other_line(loc, host::TimerLine::arch_timer));
    CRUCIBLE_TEST_ASSERT(kTest, is_other_line(arch, host::TimerLine::local_timer));
    CRUCIBLE_TEST_ASSERT(
        kTest, is_other_line(TextView{" NMI:  1  2  3  Non-maskable interrupts"}, host::TimerLine::local_timer));
    CRUCIBLE_TEST_ASSERT(kTest, breaks_as(TextView{" LOC:   100   200"}, host::TimerLineBreak::short_row));
    CRUCIBLE_TEST_ASSERT(kTest, breaks_as(TextView{" LOC:   100   x   300   Local"}, host::TimerLineBreak::bad_count));
    ::fixy::check::pass(kTest, "the lines LOC and arch_timer parse, with the break of a short row and a bad count\n");
}

// The schedstat of three numbers, and none for fewer.  The nanoseconds of
// the ticks of procfs at a rate, and none for a rate of zero or a result past
// 64 bits.
void test_parses_the_schedstat_and_the_ticks() {
    CRUCIBLE_TEST_ASSERT(
        kTest, host::schedstat_of_text(TextView{"123 456 7\n"}).is_some_and([](host::ThreadSchedStat const& stat) {
            return stat.run_time.raw() == 123 && stat.run_delay.raw() == 456 && stat.timeslices.raw() == 7;
        }));
    CRUCIBLE_TEST_ASSERT(kTest, host::schedstat_of_text(TextView{"123 456"}).is_none());
    host::ProcfsTickRate const hundred{.per_second = host::ProcfsTicks{100}};
    CRUCIBLE_TEST_ASSERT(
        kTest, host::nanoseconds_of(host::ProcfsTicks{250}, hundred).is_some_and([](host::SpanNanoseconds span) {
            return span.raw() == 2500000000U;
        }));
    CRUCIBLE_TEST_ASSERT(kTest, host::nanoseconds_of(host::ProcfsTicks{250}, host::ProcfsTickRate{}).is_none());
    host::ProcfsTickRate const one{.per_second = host::ProcfsTicks{1}};
    CRUCIBLE_TEST_ASSERT(kTest, host::nanoseconds_of(host::ProcfsTicks{~std::uint64_t{0}}, one).is_none());
    ::fixy::check::pass(kTest, "the schedstat and the ticks of procfs parse with no wrap\n");
}

// The stat line of a process gives the count of its threads and the end of its first thread, also with
// a name that holds a blank and a parenthesis.  A short line gives none.
void test_parses_the_threads_of_a_process() {
    TextView const running{"7 (a b) c) S 1 7 7 0 -1 4194304 1 2 3 4 5 6 7 8 20 0 3 0 99 1024 2\n"};
    CRUCIBLE_TEST_ASSERT(kTest, host::threads_of_stat(running).is_some_and([](host::ProcessThreads const& threads) {
        return threads.count == 3 && !threads.has_first_ended;
    }));
    TextView const ended{"7 (name) Z 1 7 7 0 -1 4194304 1 2 3 4 5 6 7 8 20 0 2 0 99 1024 2\n"};
    CRUCIBLE_TEST_ASSERT(kTest, host::threads_of_stat(ended).is_some_and([](host::ProcessThreads const& threads) {
        return threads.count == 2 && threads.has_first_ended;
    }));
    CRUCIBLE_TEST_ASSERT(kTest, host::threads_of_stat(TextView{"7 (name) S 1 7 7 0\n"}).is_none());
    CRUCIBLE_TEST_ASSERT(kTest, host::threads_of_stat(TextView{"7 name S"}).is_none());
    ::fixy::check::pass(kTest, "the stat line of a process gives its threads\n");
}

// The live reads give a result on this host, and the facts agree with each
// other.
void test_reads_this_host() {
    CRUCIBLE_TEST_ASSERT(kTest, host::read_timekeeping_facts(kTest.cap().io, kTest.cap().block)
                                    .is_ok_and([](host::TimekeepingFacts const& facts) {
                                        return facts.current.is_none_or(
                                            [&facts](host::KernelClock clock) { return facts.available.test(clock); });
                                    }));
    CRUCIBLE_TEST_ASSERT(kTest, host::read_idle_facts(kTest.cap().io, kTest.cap().block).is_ok());
    CRUCIBLE_TEST_ASSERT(kTest, host::read_idle_states(kTest.cap().alloc, kTest.cap().io, kTest.cap().block, cpu_of(0))
                                    .is_ok_and([](host::IdleStates const& states) {
                                        bool is_named = true;
                                        for (host::IdleState const& state : states.view())
                                            is_named = is_named && state.name.size() > 0;
                                        return is_named;
                                    }));
    CRUCIBLE_TEST_ASSERT(kTest, host::read_procfs_tick_rate().is_some_and(
                                    [](host::ProcfsTickRate rate) { return rate.per_second.raw() > 0; }));
    ::fixy::check::pass(kTest, "the facts of the start of this host read\n");
}

// The steal of each CPU and the counts of the local timer read on this host.
// The two name the same CPUs in increasing order, as /proc/stat and
// /proc/interrupts list the online CPUs.
void test_reads_the_counters_of_this_host() {
    auto steal = host::read_cpu_steal(kTest.cap().alloc, kTest.cap().io, kTest.cap().block, kTest.cap().nondet);
    CRUCIBLE_TEST_ASSERT(kTest, steal.is_ok());
    ::fixy::HeapArray<host::CpuSteal> const steals =
        static_cast<decltype(steal)&&>(steal).expect("the steal of this host");
    CRUCIBLE_TEST_ASSERT(kTest, steals.size() > 0);
    std::uint32_t previous = 0;
    bool is_first = true;
    for (host::CpuSteal const& each : steals.view()) {
        CRUCIBLE_TEST_ASSERT(kTest, is_first || each.cpu.raw() > previous);
        previous = each.cpu.raw();
        is_first = false;
    }
    auto timers =
        host::read_local_timer_counts(kTest.cap().alloc, kTest.cap().io, kTest.cap().block, kTest.cap().nondet);
    CRUCIBLE_TEST_ASSERT(kTest, timers.is_ok());
    ::fixy::Option<host::LocalTimerCounts> found = static_cast<decltype(timers)&&>(timers).expect("the timer read");
    static_cast<::fixy::Option<host::LocalTimerCounts>&&>(found).match(
        [&steals](host::LocalTimerCounts counts) noexcept {
            CRUCIBLE_TEST_ASSERT(kTest, counts.counts.size() == steals.size());
        },
        []() noexcept {});
    CRUCIBLE_TEST_ASSERT(kTest, host::read_process_threads(kTest.cap().io, kTest.cap().block, kTest.cap().nondet)
                                    .is_ok_and([](host::ProcessThreads const& threads) {
                                        return threads.count >= 1 && !threads.has_first_ended;
                                    }));
    // The group of a CPU holds that CPU.
    using Group = ::foundation::algebra::lattices::AffinityMask;
    CRUCIBLE_TEST_ASSERT(kTest, host::read_l3_group(kTest.cap().io, kTest.cap().block, cpu_of(0))
                                    .is_ok_and([](::fixy::Option<Group> const& given) {
                                        return given.is_none_or([](Group const& cpus) { return cpus.contains(0); });
                                    }));
    auto stat = host::read_thread_schedstat(kTest.cap().io, kTest.cap().block, kTest.cap().nondet);
    CRUCIBLE_TEST_ASSERT(kTest, stat.is_ok_and([](::fixy::Option<host::ThreadSchedStat> const& given) {
        return given.is_none_or([](host::ThreadSchedStat const& thread) { return thread.timeslices.raw() > 0; });
    }));
    auto ended = host::read_task_schedstat(kTest.cap().io, kTest.cap().block, kTest.cap().nondet,
                                           ::fixy::process::ThreadId{0x7FFFFFF0U});
    CRUCIBLE_TEST_ASSERT(
        kTest, ended.is_ok_and([](::fixy::Option<host::ThreadSchedStat> const& given) { return given.is_none(); }));
    ::fixy::check::pass(kTest, "the counters of this host read, and a missing thread gives none\n");
}

}  // namespace

int main() {
    test_parses_the_clocksources();
    test_parses_the_idle_names();
    test_parses_the_steal_of_a_line();
    test_parses_the_times_and_the_steal_share_of_a_line();
    test_parses_the_interrupt_columns();
    test_parses_the_timer_lines();
    test_parses_the_schedstat_and_the_ticks();
    test_parses_the_threads_of_a_process();
    test_reads_this_host();
    test_reads_the_counters_of_this_host();
    return 0;
}
