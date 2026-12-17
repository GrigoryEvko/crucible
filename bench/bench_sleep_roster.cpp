// Bench of the sleep and the wake of fixy/concurrent/SleepRoster.h.
//
// Rows
//   Each row runs N workers of one roster, and the main thread posts one job
//   at a time.  A sample is the time from the publish of a job to its take by
//   a worker, read by the main thread.
//     searching  the post comes right after the take of the job before, so
//                the workers still search, and a post makes no futex wake
//     parked     the post comes when each worker parks, so a post wakes one
//                worker through its slot
//   Each line gives the p50, the p99 and the most time of the samples in
//   nanoseconds, and the futex wakes of the row for its posts.  A storm of
//   wakes shows as more wakes than posts: the protocol wakes at most one
//   worker for each post.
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
#include <fixy/os/ThreadTasks.h>
#include <foundation/effects/Ctx.h>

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

// The jobs of a row and its end, which the workers and the poster share.
struct Board {
    ::fixy::Atomic<std::uint64_t> available{0};
    ::fixy::Atomic<std::uint64_t> taken{0};
    ::fixy::Atomic<bool> is_stopped{false};
};

// The samples of a row and its futex wakes.
struct RowResult {
    Samples samples{};
    std::uint64_t wakes = 0;
    bool has_lost_a_job = false;
};

// The value of rank in the samples: the value with at most rank samples
// below it and more than rank samples at or below it.  Complexity: O(n^2) for
// the n samples.
[[nodiscard]] std::uint64_t value_of_rank(::fixy::View<std::uint64_t const> samples, std::size_t rank) noexcept {
    for (std::uint64_t const value : samples) {
        std::size_t below = 0;
        std::size_t at_or_below = 0;
        for (std::uint64_t const other : samples) {
            below += other < value ? 1 : 0;
            at_or_below += other <= value ? 1 : 0;
        }
        if (below <= rank && at_or_below > rank) return value;
    }
    return 0;
}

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
    Roster roster{places.view()};
    Board board{};
    auto const worker = [&roster, &board, spread](::fixy::thread::BesideIndex index) noexcept {
        ::fixy::CpuIndex const cpu =
            spread.of_slot(bench::ThreadSlot{index.raw() + 1}).expect("a row has at most the slots of the spread");
        bench::pin_calling_thread_to(cpu).expect("the pin of a worker to the CPU of its slot");
        RosterCtx const ctx{eff::testing::bg()};
        Roster::Seat seat = roster.claim_seat(cc::RosterWorker{index.raw()});
        while (true) {
            bool const is_stop = seat.find_work(ctx,
                                                [&board]() noexcept -> ::fixy::Option<bool> {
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
            auto const is_each_parked = [&roster, count]() noexcept {
                return roster.counts(kSnapshot).sleeping == count.raw();
            };
            auto const is_taken = [&board, post]() noexcept { return board.taken.load_acquire() == post + 1; };
            if (moment == PostMoment::parked) result.has_lost_a_job = !wait_until(is_each_parked);
            if (post == 1) wakes_before = roster.count_wakes(kSnapshot);
            std::uint64_t const started_ns = bench::detail::read_monotonic_ns();
            static_cast<void>(board.available.fetch_add_acq_rel(1));
            roster.post(ctx, ::fixy::none);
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

// Prints one row.
void print_row(WorkerCount count, PostMoment moment, RowResult const& result) noexcept {
    ::fixy::View<std::uint64_t const> const samples = result.samples.view();
    std::size_t const size = samples.size();
    if (result.has_lost_a_job || size == 0) {
        ::fixy::fatal("a row of {} workers lost a job: a post woke no worker", count.raw());
    }
    bench::print("roster {} workers {}  p50={} ns  p99={} ns  max={} ns  wakes={} for {} posts\n",
                 std::uint64_t{count.raw()},
                 moment == PostMoment::searching ? ::fixy::TextView{"searching"} : ::fixy::TextView{"parked   "},
                 value_of_rank(samples, size / 2), value_of_rank(samples, size * 99 / 100),
                 value_of_rank(samples, size - 1), result.wakes, std::uint64_t{size});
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
    for (WorkerCount const count : counts) {
        for (PostMoment const moment : ::fixy::FixedArray<PostMoment, 2>{PostMoment::searching, PostMoment::parked}) {
            print_row(count, moment, run_row(count, moment, spread));
        }
    }
    return 0;
}
