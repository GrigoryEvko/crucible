#pragma once

// The small programs of the two tests of the roster of fixy/concurrent/SleepRoster.h.
//
//   test_model_sleep_roster          no job waits beside a worker that sleeps
//   test_model_sleep_roster_orders   the orders that each program needs
//
// Each program has as many jobs as workers, and each worker ends with one job.  So a
// lost wake leaves a worker that sleeps for ever, and that is a failure of the search.
// The near search of a worker finds nothing and reads nothing, because a near search
// can leave out each place.  The search of the own reach finds nothing too, because no
// job of the queue is for one worker alone.  So the wide searches of the protocol find
// each job, and the rounds before them add no step.  Each program takes both budgets of a
// roster: no spin before a sleep, and a spin that looks at the counter of the events.

#include "Litmus.h"
#include "Runtime.h"

#include <fixy/Core.h>
#include <fixy/Ctx.h>
#include <fixy/concurrent/SleepRoster.h>
#include <fixy/os/Futex.h>
#include <foundation/core/Atomic.h>
#include <foundation/effects/Ctx.h>

#include <cstddef>
#include <cstdint>
#include <utility>

namespace crucible::test::model::roster {

namespace eff = ::foundation::effects;
namespace core = ::foundation::core;
namespace cc = ::fixy::concurrent;
using cc::QueueBefore;
using cc::RosterWorker;
using cc::SearchReach;

[[nodiscard]] constexpr ::fixy::BgLoadCtx grant_context() noexcept { return ::fixy::BgLoadCtx{eff::testing::bg()}; }

[[nodiscard]] inline ::fixy::futex::FutexKey futex_key() noexcept {
    return ::fixy::mint_grant_key<::fixy::atom::syscall::SyscallId::futex>(grant_context());
}

inline constexpr std::size_t kMostWorkers = 2;
using Roster = cc::SleepRoster<kMostWorkers>;
inline constexpr ::fixy::FixedArray<cc::WorkerPlace, kMostWorkers> kPlaces{};

// The rounds of a search before a sleep are a spin with a count.  Only its first pause
// follows an operation, so one pause for each time that the worker searches is enough.
inline constexpr Limits kRounds{.idle_pauses = 4, .is_counter_still = true};
// Two workers beside a poster have too many executions, so their search has a bound.  A
// green answer holds for the executions with at most one preemption.
inline constexpr Limits kOnePreemption{.preemptions = 1, .idle_pauses = 4, .is_counter_still = true};

enum class LeftJobs : std::uint8_t {
    wake_a_sleeper,
    leave,
};

// The jobs of one queue, and the steps of a worker and of a poster.
class Pool final {
public:
    Pool(Run run, std::size_t workers) noexcept
        : roster_{kPlaces.view().prefix_up_to(workers), pick_spin_budget(run)} {}

    // Publishes count jobs with one post.
    void post(std::uint32_t count) noexcept {
        QueueBefore const before = jobs_.fetch_add_acq_rel(count) == 0 ? QueueBefore::empty : QueueBefore::holding;
        roster_.post(futex_key(), core::none, cc::PostedJobs{count}, before);
    }
    // Publishes the job of worker 0, and wakes this worker alone.
    void post_to_first() noexcept {
        static_cast<void>(jobs_.fetch_add_acq_rel(1));
        roster_.wake_one(futex_key(), RosterWorker{0});
    }

    // Ends each search, also one of a worker that sleeps.
    void stop() noexcept {
        is_stopped_.store_release(1);
        roster_.wake_each(futex_key());
    }

    // The life of a worker with one job.  At the end of its search it wakes a sleeper for
    // each job that it leaves, or it does not.
    template <LeftJobs Left = LeftJobs::wake_a_sleeper>
    void run_worker(std::uint32_t index) noexcept {
        RosterWorker const worker{index};
        auto seat = roster_.claim_seat(worker);
        static_cast<void>(
            seat.find_work(grant_context(), [this](SearchReach reach) noexcept { return search_(reach); }));
        if constexpr (Left == LeftJobs::wake_a_sleeper)
            roster_.wake_for_left_jobs(futex_key(), worker, [this](std::uint32_t most) noexcept {
                return ::fixy::min(jobs_.load_acquire(), most);
            });
        std::move(seat).release();
    }

    [[nodiscard]] bool is_empty() const noexcept { return jobs_.load_acquire() == 0; }

private:
    [[nodiscard]] ::fixy::Option<std::uint32_t> search_(SearchReach reach) noexcept {
        if (reach != SearchReach::wide) return ::fixy::none;
        for (std::uint32_t count = jobs_.load_acquire(); count != 0; count = jobs_.load_acquire())
            if (jobs_.cas_seq_cst(count, count - 1).is_ok()) return ::fixy::some(count);
        if (is_stopped_.load_acquire() != 0) return ::fixy::some(std::uint32_t{0});
        return ::fixy::none;
    }

    Roster roster_;
    core::Atomic<std::uint32_t> jobs_{0};
    core::Atomic<std::uint32_t> is_stopped_{0};
};

// One worker and one post.
inline void run_one_job(Run run) noexcept {
    Pool pool{run, 1};
    run.threads([&]() noexcept { pool.run_worker(0); }, [&]() noexcept { pool.post(1); });
    run.require(pool.is_empty(), "a job is left");
}

// One worker, and a job for this worker by its name.
inline void run_named_wake(Run run) noexcept {
    Pool pool{run, 1};
    run.threads([&]() noexcept { pool.run_worker(0); }, [&]() noexcept { pool.post_to_first(); });
    run.require(pool.is_empty(), "a job is left");
}

// One worker with no job, and the stop of the pool.
inline void run_stop(Run run) noexcept {
    Pool pool{run, 1};
    run.threads([&]() noexcept { pool.run_worker(0); }, [&]() noexcept { pool.stop(); });
}

// Two workers, and one post of two jobs.
inline void run_post_of_two(Run run) noexcept {
    Pool pool{run, 2};
    run.threads([&]() noexcept { pool.run_worker(0); }, [&]() noexcept { pool.run_worker(1); },
                [&]() noexcept { pool.post(2); });
    run.require(pool.is_empty(), "a job is left");
}

// Two workers and two posts.  The two posts can count one worker that searches, and
// this worker takes one job only.  When it does not look for the job that it leaves, the
// job waits beside the worker that sleeps.
template <LeftJobs Left>
void run_two_posts(Run run) noexcept {
    Pool pool{run, 2};
    run.threads([&]() noexcept { pool.run_worker<Left>(0); }, [&]() noexcept { pool.run_worker<Left>(1); },
                [&]() noexcept {
                    pool.post(1);
                    pool.post(1);
                });
    run.require(pool.is_empty(), "a job is left");
}

}  // namespace crucible::test::model::roster
