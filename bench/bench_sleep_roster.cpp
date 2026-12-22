// Bench of the sleep and the wake of fixy/concurrent/SleepRoster.h.
//
// Rows
//   Each row runs N workers of one roster, and the main thread posts one job
//   at a time.  A sample is the time from the publish of a job to its take by
//   a worker, read by the main thread.
//     searching  the post comes right after the take of the job before, so
//                the workers still search, and a post makes no futex wake
//     parked     the post comes when each worker counts as sleeping and its
//                thread sleeps in the kernel (the state S of procfs), so a
//                post wakes one worker through its slot
//   Each line gives the p50, the p99 and the most time of the samples in
//   nanoseconds, and the futex wakes of the row for its posts.  Each row is a
//   report of the harness (bench::report_of_samples).  A storm of
//   wakes shows as more wakes than posts: a post of one job into an empty
//   queue wakes at most one worker.  The roster has the zero budget, so no
//   worker spins before its park.
//
// Places
//   Worker k runs on the CPU of slot k + 1 of the spread of the run (the
//   spread of a run of bench/bench_harness.h), and the main thread on slot 0.
//   The roster puts the workers of eight slots in one group, as a pool puts
//   the workers of one L3 group.
//
// Commands
//   The rows of 2 and 4 workers on a claim of 5 cores:
//       python3 utils/bin/loop bench bench_sleep_roster
//   The rows of other counts, after the program name, on a claim of one core
//   more than the largest count:
//       python3 utils/bin/loop bench --cores 7 --command -- build-bench/bench/bench_sleep_roster 2 6
//   With no claim, the bench marks the rows as noisy.

#include <fixy/Core.h>
#include <fixy/Ctx.h>
#include <fixy/concurrent/SleepRoster.h>
#include <fixy/os/Args.h>
#include <fixy/os/Process.h>
#include <fixy/os/ThreadTasks.h>
#include <foundation/effects/Ctx.h>
#include <foundation/os/File.h>
#include <foundation/os/PathText.h>

#include <cstdint>
#include <utility>

#include "bench_harness.h"

namespace {

namespace eff = ::foundation::effects;
namespace cc = ::fixy::concurrent;

// A context of a worker or of the poster, which may use the futex.
using RosterCtx =
    eff::Ctx<eff::Bg,
             eff::Row<eff::Effect::Bg, eff::Effect::Alloc, eff::Effect::IO, eff::Effect::Block, eff::Effect::Nondet>>;

constexpr eff::cap::Nondet kSnapshot = eff::testing::test().nondet;

// The workers of one row at most, the samples of one row, and the most
// pauses of a wait of the poster.
constexpr std::size_t kMostWorkers = 511;
constexpr std::size_t kSamples = 2000;
constexpr std::uint64_t kWaitMost = std::uint64_t{1} << 26;
constexpr std::size_t kMostRows = 16;
// The workers of one group of the roster.
constexpr std::uint32_t kGroupWorkers = 8;

using Roster = cc::SleepRoster<kMostWorkers>;
using Samples = ::fixy::FixedList<std::uint64_t, kSamples>;
using WorkerCount = ::fixy::Id<struct WorkerCountTag, std::uint32_t>;

// How the poster times a post.
enum class PostMoment : std::uint8_t {
    searching,
    parked,
};

// The jobs of a row and its end, which the workers and the poster share, and
// the thread id of each worker, which the poster reads to see a worker asleep
// in the kernel.  A worker that did not store its id yet holds 0.
struct Board {
    ::fixy::Atomic<std::uint64_t> available{0};
    ::fixy::Atomic<std::uint64_t> taken{0};
    ::fixy::Atomic<bool> is_stopped{false};
    ::fixy::FixedArray<::fixy::Atomic<std::uint32_t>, kMostWorkers> threads{};
};

// True when the thread sleeps in the kernel: the state field of
// /proc/self/task/TID/stat is S, as for a thread that waits on a futex.  The
// count sleeping of a roster also counts a worker that marked its slot and has
// not reached its futex wait yet, so that count alone reads no sleep in the
// kernel.  Complexity: one read of a file of procfs.
[[nodiscard]] bool is_thread_asleep(std::uint32_t thread) noexcept {
    if (thread == 0) return false;
    ::fixy::FixedText<24> digits{};
    static_cast<void>(::fixy::format(digits, "{}", thread).expect("an id fits 24 characters"));
    ::foundation::os::PathText<64> path{};
    path.append(::fixy::TextView{"/proc/self/task/"}).expect("a path of procfs fits 64 characters");
    path.append(digits.view()).expect("a path of procfs fits 64 characters");
    path.append(::fixy::TextView{"/stat"}).expect("a path of procfs fits 64 characters");
    ::fixy::FixedText<1024> stat{};
    bool const is_read = ::foundation::os::mint_absolute_path_text(path).match(
        [&stat](auto absolute) noexcept {
            return ::foundation::os::read_file(::bench::detail::file_reads.io, ::bench::detail::file_reads.block,
                                               absolute.c_text(), stat)
                .is_ok();
        },
        [](::foundation::os::Errno) noexcept { return false; });
    if (!is_read) return false;
    // The state is the first field after the name, which ends at the last ')'.
    std::size_t position = 0;
    std::size_t name_end = stat.size();
    for (char const character : stat.view()) {
        if (character == ')') name_end = position;
        ++position;
    }
    return stat.view().suffix_after(name_end + 2).prefix_up_to(1) == ::fixy::TextView{"S"};
}

// The samples of a row and its futex wakes.
struct RowResult {
    Samples samples{};
    std::uint64_t wakes = 0;
    bool has_lost_a_job = false;
};

// Waits until pred holds, for at most kWaitMost pauses.  True when it held.
template <class Pred>
[[nodiscard]] bool wait_until(Pred const& pred) noexcept {
    for (std::uint64_t pause = 0; pause < kWaitMost; ++pause) {
        if (pred()) return true;
        CRUCIBLE_SPIN_PAUSE;
    }
    return pred();
}

// The places of count workers: kGroupWorkers in each group, one node.
[[nodiscard]] ::fixy::FixedList<cc::WorkerPlace, kMostWorkers> places_of(WorkerCount count) noexcept {
    ::fixy::FixedList<cc::WorkerPlace, kMostWorkers> places{};
    for (std::uint32_t index = 0; index < count.raw(); ++index) {
        cc::PlaceGroup const group{
            ::fixy::narrow<std::uint16_t>(index / kGroupWorkers).expect("a group of at most kMostWorkers workers")};
        static_cast<void>(places.append(cc::WorkerPlace{.group = group, .node = cc::PlaceNode{0}})
                              .expect("a row has at most kMostWorkers workers"));
    }
    return places;
}

// One row: count workers, and kSamples posts at the moment.
[[nodiscard]] RowResult run_row(WorkerCount count, PostMoment moment, bench::Spread const& spread) noexcept {
    ::fixy::FixedList<cc::WorkerPlace, kMostWorkers> const places = places_of(count);
    Roster roster{places.view(), ::foundation::os::WaitBudget::zero()};
    Board board{};
    auto const worker = [&roster, &board, spread](::fixy::thread::BesideIndex index) noexcept {
        ::fixy::CpuIndex const cpu =
            spread.of_slot(bench::ThreadSlot{index.raw() + 1}).expect("a row has at most the slots of the spread");
        bench::pin_calling_thread_to(cpu).expect("the pin of a worker to the CPU of its slot");
        RosterCtx const ctx{eff::testing::bg()};
        board.threads.with_element(
            ::fixy::Index<kMostWorkers>::check(index.raw()).expect("a row has at most kMostWorkers workers"),
            [&ctx](::fixy::Atomic<std::uint32_t>& thread) noexcept {
                thread.store_release(static_cast<std::uint32_t>(::fixy::process::current_thread(ctx)));
            });
        Roster::Seat seat = roster.claim_seat(cc::RosterWorker{index.raw()});
        while (true) {
            bool const is_stop = seat.find_work(ctx,
                                                [&board](cc::SearchReach /*reach*/) noexcept -> ::fixy::Option<bool> {
                                                    if (board.is_stopped.load_acquire()) return ::fixy::some(true);
                                                    std::uint64_t jobs = board.available.load_acquire();
                                                    while (jobs > 0) {
                                                        if (board.available.cas_seq_cst(jobs, jobs - 1).is_ok())
                                                            return ::fixy::some(false);
                                                        jobs = board.available.load_acquire();
                                                    }
                                                    return ::fixy::none;
                                                })
                                     .expect("a search of the row gives a value");
            if (is_stop) break;
            static_cast<void>(board.taken.fetch_add_acq_rel(1));
        }
        std::move(seat).release();
    };
    auto const poster = [&roster, &board, count, moment]() noexcept {
        RosterCtx const ctx{eff::testing::bg()};
        RowResult result{};
        std::uint64_t wakes_before = 0;
        // Post 0 warms the workers, which start and pin themselves, and the
        // row times the posts after it.
        for (std::uint64_t post = 0; post <= kSamples && !result.has_lost_a_job; ++post) {
            // Each worker counts as sleeping and sleeps in the kernel, so the
            // post meets workers that wait on their futex words.
            auto const is_each_parked = [&roster, &board, count]() noexcept {
                if (roster.counts(kSnapshot).sleeping != count.raw()) return false;
                for (std::uint32_t index = 0; index < count.raw(); ++index) {
                    std::uint32_t const thread =
                        board.threads.view().get(index).expect("a worker of the row")->load_acquire();
                    if (!is_thread_asleep(thread)) return false;
                }
                return true;
            };
            auto const is_taken = [&board, post]() noexcept { return board.taken.load_acquire() == post + 1; };
            if (moment == PostMoment::parked) result.has_lost_a_job = !wait_until(is_each_parked);
            if (post == 1) wakes_before = roster.count_wakes(kSnapshot);
            std::uint64_t const started_ns = bench::detail::read_monotonic_ns();
            static_cast<void>(board.available.fetch_add_acq_rel(1));
            roster.post(ctx, ::fixy::none, cc::PostedJobs{1}, cc::QueueBefore::empty);
            if (!wait_until(is_taken)) result.has_lost_a_job = true;
            std::uint64_t const ended_ns = bench::detail::read_monotonic_ns();
            if (post == 0) continue;
            static_cast<void>(result.samples.append(ended_ns - started_ns).expect("a row has kSamples samples"));
        }
        result.wakes = roster.count_wakes(kSnapshot) - wakes_before;
        board.is_stopped.store_release(true);
        roster.wake_each(ctx);
        return result;
    };
    return ::fixy::thread::run_beside_each(RosterCtx{eff::testing::bg()}, ::fixy::thread::ThreadOptions{},
                                           ::fixy::thread::BesideCount<kMostWorkers>::check(count.raw())
                                               .expect("a row has at most kMostWorkers workers"),
                                           worker, poster)
        .expect("the bench starts the workers of the row");
}

// The reports of the two moments of each count.
using RowReports = ::fixy::FixedList<bench::Report, 2 * kMostRows>;

// Prints one row, and keeps its report for the JSON tail.
void keep_row(RowReports& reports, WorkerCount count, PostMoment moment, RowResult const& result) noexcept {
    ::fixy::View<std::uint64_t const> const samples = result.samples.view();
    if (result.has_lost_a_job || samples.size() != kSamples) {
        ::fixy::fatal("a row of {} workers lost a job: a post woke no worker", count.raw());
    }
    ::fixy::HeapArray<double> times = ::fixy::mint_heap_array_with<double>(
        eff::testing::test().alloc, ::fixy::HeapCount<double>::constant<kSamples>(),
        [&samples](std::size_t index) noexcept {
            return static_cast<double>(*samples.get(index).expect("a row has kSamples samples"));
        });
    bench::Report report =
        bench::report_of_samples(bench::format_name("roster {} workers {}", std::uint64_t{count.raw()},
                                                    moment == PostMoment::searching ? ::fixy::TextView{"searching"}
                                                                                    : ::fixy::TextView{"parked"}),
                                 ::fixy::ElementCount{1}, times);
    bench::print("{}  p50={} ns  p99={} ns  max={} ns  wakes={} for {} posts\n", report.name.view(),
                 ::fixy::Fixed<0>{report.pct.p50}, ::fixy::Fixed<0>{report.pct.p99}, ::fixy::Fixed<0>{report.pct.max},
                 result.wakes, std::uint64_t{kSamples});
    bench::add_report(reports, std::move(report));
}

// The counts of workers of the rows: each count after the program name, or
// 2 and 4 when they fit the slots of the spread less one.
[[nodiscard]] ::fixy::FixedList<WorkerCount, kMostRows> counts_of(::fixy::os::Args const& arguments,
                                                                  bench::Spread const& spread) noexcept {
    ::fixy::FixedList<WorkerCount, kMostRows> counts{};
    std::size_t const most = spread.count() > 1 ? spread.count() - 1 : 0;
    bool is_program = true;
    for (::fixy::CText const argument : arguments) {
        if (is_program) {
            is_program = false;
            continue;
        }
        std::uint32_t const count =
            ::fixy::parse<std::uint32_t>(argument.view())
                .match([](std::uint32_t parsed) noexcept { return parsed; },
                       [&argument](::fixy::ParseError) noexcept -> std::uint32_t {
                           ::fixy::fatal("the argument '{}' is not a count of workers", argument.view());
                       });
        if (count == 0 || count > most || count > kMostWorkers) {
            ::fixy::fatal("a row of {} workers needs more than the {} slots of the run", count, most + 1);
        }
        static_cast<void>(counts.append(WorkerCount{count}).expect("a run has at most kMostRows rows"));
    }
    if (counts.size() == 0) {
        for (std::uint32_t const count : ::fixy::FixedArray<std::uint32_t, 2>{2u, 4u}) {
            if (count <= most) static_cast<void>(counts.append(WorkerCount{count}).expect("two rows fit"));
        }
    }
    return counts;
}

}  // namespace

int main() {
    bench::Spread const spread = bench::Spread::of_calling_thread();
    if (spread.source() != bench::SpreadSource::Claim) {
        bench::print("  no claimed core: other work can use the CPUs of the workers, so each row is noisy\n");
    }
    ::fixy::FixedList<WorkerCount, kMostRows> const counts = counts_of(::fixy::os::args(), spread);
    RowReports reports{};
    for (WorkerCount const count : counts) {
        for (PostMoment const moment : ::fixy::FixedArray<PostMoment, 2>{PostMoment::searching, PostMoment::parked}) {
            keep_row(reports, count, moment, run_row(count, moment, spread));
        }
    }
    bench::emit_reports_json(reports.view(), bench::env_json());
    return 0;
}
