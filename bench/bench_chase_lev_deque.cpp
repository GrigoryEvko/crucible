// Bench of the work-stealing deque of fixy/concurrent/ChaseLevDeque.h.
//
// Steps
//   Each row gives the latency of one step of the owner or of a thief on a
//   deque that one thread holds in its own cache, with the sink of
//   bench::do_not_optimize in each sample.  The stress tests of
//   test/test_chase_lev_deque.cpp run the same steps on several threads.
//   Each step is one call to a function of its own, aligned to 64 bytes and
//   never inlined, so the code of a row does not move one step against the
//   other, and the instructions of each step stand apart in the binary.  Each
//   line gives the percentiles of one row in picoseconds, and the coefficient
//   of variation in thousandths.  Each row is a report of the harness, so
//   loop bench judges it.
//
// Drains
//   A drain row gives the time that N thieves take to drain kDrainTasks tasks
//   from the deque of one owner, which holds each task before the thieves
//   start.  The cells hold a TaskIndex, and a thief takes one task with each
//   steal_top.  A thief ends at the first StealEmpty, and it tries a
//   StealRetry again.  Each task adds its index into a sum of the thief, and
//   the main thread then makes sure that each task came out one time.  Thief
//   k runs on the CPU of slot k of the spread of the run (the spread of a run
//   of bench/bench_harness.h), and the main thread on slot 0 starts the
//   thieves and reads the clock.  Each row runs kDrainRuns times, and its
//   line gives the median, the least and the most time of a run, and the
//   spread: the most less the least, over the median.  A drain row is a line
//   of text and no report, so loop bench does not judge it, and no number of
//   it is of record.
//
// Commands
//   The steps and the drains of 2, 4, 8 and 15 thieves, on the cores of a
//   claim of loop bench.  A count above the slots of the claim less one gives
//   no row:
//       python3 utils/bin/loop bench --cores 16 bench_chase_lev_deque
//   Only the drains, of each count after the word drain, on the cores of a
//   claim:
//       python3 utils/bin/loop bench --cores 15 --command -- build-bench/bench/bench_chase_lev_deque drain 2 4 8 14
//   The same rows with no claim run on CPUs that other work can use, so each
//   row is noisy.

#include <fixy/Core.h>
#include <fixy/concurrent/ChaseLevDeque.h>
#include <fixy/os/Args.h>
#include <fixy/os/ThreadTasks.h>
#include <foundation/Linear.h>
#include <foundation/core/Ref.h>

#include <cstdint>
#include <utility>

#include "bench_harness.h"

namespace {

using Deque = ::fixy::concurrent::ChaseLevDeque<std::uint64_t, 1024>;
using Owner = Deque::OwnerEnd;
using Stealer = Deque::StealerEnd;
using ::fixy::concurrent::StealEmpty;
using ::fixy::concurrent::StealRetry;
using ::fixy::concurrent::TaskIndex;

// A time in nanoseconds, as the nearest count of picoseconds.
[[nodiscard]] std::uint64_t picoseconds(double nanoseconds) noexcept {
    return static_cast<std::uint64_t>(nanoseconds * 1000.0 + 0.5);
}

// The reports of the steps.
using StepReports = ::fixy::FixedList<bench::Report, 4>;

// Writes one line, the name of the row and the percentiles of its samples, and
// keeps the report for the JSON tail.
void keep_row(StepReports& reports, bench::Report measured) noexcept {
    bench::print("{}  p50={} ps  p99={} ps  p99.9={} ps  max={} ps  cv={} permille\n", measured.name.view(),
                 picoseconds(measured.pct.p50), picoseconds(measured.pct.p99), picoseconds(measured.pct.p99_9),
                 picoseconds(measured.pct.max), static_cast<std::uint64_t>(measured.pct.cv * 1000.0 + 0.5));
    bench::add_report(reports, std::move(measured));
}

// The item of a take, or zero for no item.
[[nodiscard]] std::uint64_t item_or_zero(::fixy::Option<std::uint64_t> taken) noexcept {
    return std::move(taken).match([](std::uint64_t item) noexcept { return item; },
                                  []() noexcept { return std::uint64_t{0}; });
}

// The item of a steal, or zero for StealEmpty and StealRetry.
[[nodiscard]] std::uint64_t item_or_zero(::fixy::concurrent::Steal<std::uint64_t> stolen) noexcept {
    return std::move(stolen).match([](std::uint64_t item) noexcept { return item; },
                                   [](StealEmpty) noexcept { return std::uint64_t{0}; },
                                   [](StealRetry) noexcept { return std::uint64_t{0}; });
}

[[gnu::noinline, gnu::aligned(64)]] bool push_once(Owner& owner, std::uint64_t item) noexcept {
    return owner.push_bottom(item).is_ok();
}

[[gnu::noinline, gnu::aligned(64)]] std::uint64_t pop_once(Owner& owner) noexcept {
    return item_or_zero(owner.pop_bottom());
}

[[gnu::noinline, gnu::aligned(64)]] std::uint64_t steal_once(Stealer const& stealer) noexcept {
    return item_or_zero(stealer.steal_top());
}

// The codegen rows: push then steal, and push then pop, inlined in a loop of
// the caller.  The two ends are locals of this function, so the address of
// the deque stays in a register, and the loop has the instructions of the
// deque of one object.  The function takes the OwnerEnd by move and ends it.
[[gnu::noinline, gnu::aligned(64)]] std::uint64_t run_rounds(Owner&& moved, Stealer const& thief,
                                                             std::uint64_t rounds) noexcept {
    Owner owner{std::move(moved)};
    Stealer const stealer = thief;
    std::uint64_t sum = 0;
    for (std::uint64_t round = 0; round < rounds; ++round) {
        sum += owner.push_bottom(round).is_ok() ? std::uint64_t{1} : std::uint64_t{0};
        sum += item_or_zero(stealer.steal_top());
    }
    for (std::uint64_t round = 0; round < rounds; ++round) {
        sum += owner.push_bottom(round).is_ok() ? std::uint64_t{1} : std::uint64_t{0};
        sum += item_or_zero(owner.pop_bottom());
    }
    ::foundation::linear::drop(std::move(owner));
    return sum;
}

// The rows of the owner and of a thief.  Each sample of a pair pushes one
// item and takes it back, so the deque stays near empty, and each take runs
// its path with one item: the pop wins the last item with its compare-and-
// swap, and the steal advances top with its compare-and-swap.  Each row
// borrows the OwnerEnd through a Ref, and the codegen rows end the OwnerEnd
// after the rows.
void report_steps(StepReports& reports) noexcept {
    Deque deque{};
    auto ends = ::fixy::concurrent::mint_chase_lev_ends(deque);
    auto const owner = ::foundation::core::to(ends.owner);
    Stealer const stealer = ends.stealer;

    keep_row(reports, bench::run("ChaseLevDeque push_bottom then pop_bottom", [owner] {
                 bool const is_pushed = push_once(*owner, 7);
                 bench::do_not_optimize(is_pushed);
                 std::uint64_t const item = pop_once(*owner);
                 bench::do_not_optimize(item);
             }));

    keep_row(reports, bench::run("ChaseLevDeque push_bottom then steal_top", [owner, &stealer] {
                 bool const is_pushed = push_once(*owner, 7);
                 bench::do_not_optimize(is_pushed);
                 std::uint64_t const item = steal_once(stealer);
                 bench::do_not_optimize(item);
             }));

    keep_row(reports, bench::run("ChaseLevDeque pop_bottom of an empty deque", [owner] {
                 std::uint64_t const item = pop_once(*owner);
                 bench::do_not_optimize(item);
             }));

    keep_row(reports, bench::run("ChaseLevDeque steal_top of an empty deque", [&stealer] {
                 std::uint64_t const item = steal_once(stealer);
                 bench::do_not_optimize(item);
             }));

    bench::do_not_optimize(run_rounds(std::move(ends.owner), stealer, 64));
}

// The tasks of one drain, and the cells of the deque of the owner (the
// drains).
constexpr std::uint32_t kDrainTasks = 1000000;
constexpr std::size_t kDrainCells = std::size_t{1} << 20;
// The runs of one row, and the rows of one run at most.
constexpr std::size_t kDrainRuns = 11;
constexpr std::size_t kDrainRows = 16;
// The thieves of one row at most: more than the CPUs of each host of the
// project, less the main thread.
constexpr std::size_t kMostThieves = 511;

using DrainDeque = ::fixy::concurrent::ChaseLevDeque<TaskIndex, kDrainCells>;

// The counts of thieves of a run with no count: a claim of 16 cores holds one
// core for the main thread and 15 for the thieves.
constexpr ::fixy::FixedArray<std::uint32_t, 4> kDefaultThieves{2u, 4u, 8u, 15u};

struct ThiefCountTag final {};
using ThiefCount = ::fixy::Id<ThiefCountTag, std::uint32_t>;
using ThiefIndex = ::fixy::Index<kMostThieves>;

// The tasks that one thief took, and the sum of their indices.
struct Drained {
    std::uint64_t tasks = 0;
    std::uint64_t sum = 0;
};

// The result of one thief of a run: its count of tasks, its sum and its end
// word, on a cache line of its own.  The thief writes it one time, and the
// main thread reads it after the end word.
struct alignas(64) ThiefLine {
    ::fixy::Atomic<std::uint64_t> tasks{0};
    ::fixy::Atomic<std::uint64_t> sum{0};
    ::fixy::Atomic<bool> is_done{false};
    const ::fixy::FixedArray<unsigned char,
                             64 - 2 * sizeof(::fixy::Atomic<std::uint64_t>) - sizeof(::fixy::Atomic<bool>)>
        pad_to_line{};
};

// The index of a task as a number.
[[nodiscard]] std::uint64_t number_of(TaskIndex task) noexcept { return static_cast<std::uint32_t>(task); }

// The deque of the owner of each drain.  The drains mint its ends one time
// and keep them, so no mint of the ends falls in a measured run.
DrainDeque& drain_deque() noexcept {
    static DrainDeque deque{};
    return deque;
}

// The tasks of one thief: a steal_top for each task.
[[nodiscard]] Drained drain_tasks(DrainDeque::StealerEnd const& victim) noexcept {
    Drained drained{};
    while (true) {
        bool const is_empty = victim.steal_top().match(
            [&drained](TaskIndex task) noexcept {
                ++drained.tasks;
                drained.sum += number_of(task);
                return false;
            },
            [](StealEmpty) noexcept { return true; }, [](StealRetry) noexcept { return false; });
        if (is_empty) break;
    }
    return drained;
}

// The median of the times of the runs of one row: the time with as many runs
// below it as above it.  Complexity: O(n^2) for the n runs, eleven here.
[[nodiscard]] std::uint64_t median_of(::fixy::View<std::uint64_t const> times) noexcept {
    for (std::uint64_t const time : times) {
        std::size_t below = 0;
        std::size_t equal = 0;
        for (std::uint64_t const other : times) {
            below += other < time ? 1 : 0;
            equal += other == time ? 1 : 0;
        }
        if (below <= times.size() / 2 && below + equal > times.size() / 2) return time;
    }
    return 0;
}

// The time of one run of a drain row in nanoseconds: the owner holds each
// task, the thieves start, and the main thread reads the clock when the last
// thief ends.  Each thief pins itself to the CPU of its slot and waits at a
// start word, so the clock starts when each thief is ready.  The tasks and the
// sums of the thieves must give each task one time.
[[nodiscard]] std::uint64_t run_drain(ThiefCount thieves, DrainDeque::OwnerEnd& owner,
                                      DrainDeque::StealerEnd const& victim, bench::Spread const& spread) noexcept {
    for (std::uint32_t task = 0; task < kDrainTasks; ++task) {
        if (owner.push_bottom(TaskIndex{task}).is_err()) ::fixy::fatal("the deque of a drain holds each task");
    }
    ::fixy::FixedArray<ThiefLine, kMostThieves> lines{};
    ::fixy::Atomic<bool> is_started{false};
    auto const thief = [&lines, &is_started, victim, spread](::fixy::thread::BesideIndex index) noexcept {
        ::fixy::CpuIndex const cpu =
            spread.of_slot(bench::ThreadSlot{index.raw() + 1}).expect("a row has at most the slots of the spread");
        bench::pin_calling_thread_to(cpu).expect("the pin of a thief to the CPU of its slot");
        while (!is_started.load_acquire())
            CRUCIBLE_SPIN_PAUSE;
        Drained const drained = drain_tasks(victim);
        lines.with_element(ThiefIndex::check(index.raw()).expect("a thief has a line"),
                           [&drained](ThiefLine& line) noexcept {
                               line.tasks.store_release(drained.tasks);
                               line.sum.store_release(drained.sum);
                               line.is_done.store_release(true);
                           });
    };
    auto const time_drain = [&lines, &is_started, thieves]() noexcept {
        std::uint64_t const started_ns = bench::detail::read_monotonic_ns();
        is_started.store_release(true);
        for (std::uint32_t index = 0; index < thieves.raw(); ++index) {
            ThiefLine const& line = lines.at(ThiefIndex::check(index).expect("a thief has a line"));
            while (!line.is_done.load_acquire())
                CRUCIBLE_SPIN_PAUSE;
        }
        return bench::detail::read_monotonic_ns() - started_ns;
    };
    auto const count = ::fixy::thread::BesideCount<kMostThieves>::check(thieves.raw())
                           .expect("a row has at most kMostThieves thieves");
    std::uint64_t const elapsed_ns =
        ::fixy::thread::run_beside_each(::fixy::BgLoadCtx{::foundation::effects::testing::bg()},
                                        ::fixy::thread::ThreadOptions{}, count, thief, time_drain)
            .expect("the drain starts its thieves");
    std::uint64_t tasks = 0;
    std::uint64_t sum = 0;
    for (std::uint32_t index = 0; index < thieves.raw(); ++index) {
        ThiefLine const& line = lines.at(ThiefIndex::check(index).expect("a thief has a line"));
        tasks += line.tasks.load_acquire();
        sum += line.sum.load_acquire();
    }
    std::uint64_t const expected_sum = std::uint64_t{kDrainTasks} * (kDrainTasks - 1) / 2;
    if (tasks != kDrainTasks || sum != expected_sum) {
        ::fixy::fatal("a drain gave {} tasks with the sum {}, and the owner pushed {} with the sum {}", tasks, sum,
                      kDrainTasks, expected_sum);
    }
    return elapsed_ns;
}

// The row of the drains of each count of thieves.
void report_drains(::fixy::View<ThiefCount const> counts, bench::Spread const& spread) {
    DrainDeque& deque = drain_deque();
    auto ends = ::fixy::concurrent::mint_chase_lev_ends(deque);
    DrainDeque::StealerEnd const victim = ends.stealer;
    for (ThiefCount const thieves : counts) {
        ::fixy::FixedList<std::uint64_t, kDrainRuns> times{};
        std::uint64_t least = ~std::uint64_t{0};
        std::uint64_t most = 0;
        for (std::size_t run = 0; run < kDrainRuns; ++run) {
            std::uint64_t const time = run_drain(thieves, ends.owner, victim, spread);
            static_cast<void>(times.append(time).expect("a row has at most kDrainRuns runs"));
            least = time < least ? time : least;
            most = time > most ? time : most;
        }
        std::uint64_t const median = median_of(times.view());
        std::uint64_t const spread_permille = median == 0 ? 0 : (most - least) * 1000 / median;
        bench::print("drain {} thieves  median={} us  least={} us  most={} us  spread={} permille  tasks={} M/s\n",
                     std::uint64_t{thieves.raw()}, median / 1000, least / 1000, most / 1000, spread_permille,
                     median == 0 ? std::uint64_t{0} : std::uint64_t{kDrainTasks} * 1000 / median);
    }
    ::foundation::linear::drop(std::move(ends.owner));
}

// The counts of thieves of the drain rows: each count in the arguments, or
// else 2, 4, 8 and 15, up to the slots of the spread less one.  A count in the
// arguments above the slots of the spread less one ends the process.
[[nodiscard]] ::fixy::FixedList<ThiefCount, kDrainRows> drain_counts_of(::fixy::os::Args const& arguments,
                                                                        bench::Spread const& spread) noexcept {
    ::fixy::FixedList<ThiefCount, kDrainRows> counts{};
    std::size_t const most = spread.count() > 1 ? spread.count() - 1 : 0;
    auto const add = [&counts, most](std::uint32_t thieves) noexcept {
        if (thieves > most || thieves > kMostThieves) {
            ::fixy::fatal("a drain of {} thieves needs more than the {} slots of the run", thieves, most + 1);
        }
        static_cast<void>(counts.append(ThiefCount{thieves}).expect("a run has at most kDrainRows counts"));
    };
    bool is_program = true;
    for (::fixy::CText const argument : arguments) {
        if (is_program) {
            is_program = false;
            continue;
        }
        if (argument.view() == ::fixy::TextView{"drain"}) continue;
        add(::fixy::parse<std::uint32_t>(argument.view())
                .match([](std::uint32_t parsed) noexcept { return parsed; },
                       [&argument](::fixy::ParseError) noexcept -> std::uint32_t {
                           ::fixy::fatal("the argument '{}' is not a count of thieves", argument.view());
                       }));
    }
    if (counts.size() == 0) {
        for (std::uint32_t const thieves : kDefaultThieves) {
            if (thieves <= most) add(thieves);
        }
    }
    return counts;
}

}  // namespace

int main() {
    ::fixy::os::Args const arguments = ::fixy::os::args();
    bool is_drain_only = false;
    for (::fixy::CText const argument : arguments) {
        if (argument.view() == ::fixy::TextView{"drain"}) is_drain_only = true;
    }
    StepReports reports{};
    if (!is_drain_only) report_steps(reports);
    bench::Spread const spread = bench::Spread::of_calling_thread();
    if (spread.source() != bench::SpreadSource::Claim) {
        bench::print("  no claimed core: other work can use the CPUs of the thieves, so each drain row is noisy\n");
    }
    ::fixy::FixedList<ThiefCount, kDrainRows> const counts = drain_counts_of(arguments, spread);
    report_drains(counts.view(), spread);
    bench::emit_reports_json(reports.view(), bench::env_json());
    return 0;
}
