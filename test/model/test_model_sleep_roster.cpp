// No job waits beside a worker of the roster of fixy/concurrent/SleepRoster.h that
// sleeps, in each execution of some small programs.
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
#include <foundation/Sharded.h>
#include <foundation/core/Atomic.h>
#include <foundation/effects/Ctx.h>

#include <cstddef>
#include <cstdint>
#include <utility>

namespace {

namespace model = crucible::test::model;
namespace eff = ::foundation::effects;
namespace core = ::foundation::core;
namespace cc = ::fixy::concurrent;
using cc::QueueBefore;
using cc::RosterWorker;
using cc::SearchReach;
using model::expect_failure;
using model::expect_orders;
using model::expect_success;
using model::is_large_run;

constexpr ::fixy::BgLoadCtx kContext{eff::testing::bg()};

[[nodiscard]] ::fixy::futex::FutexKey futex_key() noexcept {
    return ::fixy::mint_grant_key<::fixy::atom::syscall::SyscallId::futex>(kContext);
}

constexpr std::size_t kMostWorkers = 2;
using Roster = cc::SleepRoster<kMostWorkers>;
constexpr ::fixy::FixedArray<cc::WorkerPlace, kMostWorkers> kPlaces{};

enum class LeftJobs : std::uint8_t {
    wake_a_sleeper,
    leave,
};

// The jobs of one queue, and the steps of a worker and of a poster.
class Pool final {
public:
    Pool(model::Run run, std::size_t workers) noexcept
        : roster_{kPlaces.view().prefix_up_to(workers), model::pick_spin_budget(run)} {}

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
        static_cast<void>(seat.find_work(kContext, [this](SearchReach reach) noexcept { return search_(reach); }));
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
void run_one_job(model::Run run) noexcept {
    Pool pool{run, 1};
    run.threads([&]() noexcept { pool.run_worker(0); }, [&]() noexcept { pool.post(1); });
    run.require(pool.is_empty(), "a job is left");
}

// One worker, and a job for this worker by its name.
void run_named_wake(model::Run run) noexcept {
    Pool pool{run, 1};
    run.threads([&]() noexcept { pool.run_worker(0); }, [&]() noexcept { pool.post_to_first(); });
    run.require(pool.is_empty(), "a job is left");
}

// One worker with no job, and the stop of the pool.
void run_stop(model::Run run) noexcept {
    Pool pool{run, 1};
    run.threads([&]() noexcept { pool.run_worker(0); }, [&]() noexcept { pool.stop(); });
}

void run_each_program(model::Run run) noexcept {
    switch (run.pick(3)) {
        case 0:
            return run_one_job(run);
        case 1:
            return run_named_wake(run);
        default:
            return run_stop(run);
    }
}

// One worker, and two posters with one job each.
void run_two_posters(model::Run run) noexcept {
    Pool pool{run, 1};
    auto post = [&]() noexcept { pool.post(1); };
    run.threads([&]() noexcept { pool.run_worker(0); }, post, post);
}

// Two workers, and one post of two jobs.
void run_post_of_two(model::Run run) noexcept {
    Pool pool{run, 2};
    run.threads([&]() noexcept { pool.run_worker(0); }, [&]() noexcept { pool.run_worker(1); },
                [&]() noexcept { pool.post(2); });
    run.require(pool.is_empty(), "a job is left");
}

// Two workers and two posts.  The two posts can count one worker that searches, and
// this worker takes one job only.  When it does not look for the job that it leaves, the
// job waits beside the worker that sleeps.
template <LeftJobs Left>
void run_two_posts(model::Run run) noexcept {
    Pool pool{run, 2};
    run.threads([&]() noexcept { pool.run_worker<Left>(0); }, [&]() noexcept { pool.run_worker<Left>(1); },
                [&]() noexcept {
                    pool.post(1);
                    pool.post(1);
                });
    run.require(pool.is_empty(), "a job is left");
}

// The orders of SleepRoster.h that no program of one worker needs, one at a time.  The
// fences of a post, of a named wake and of a sleepy worker are necessary in their seq_cst
// form.  Two release orders are necessary too.  The step that puts a worker to sleep
// publishes the bit of the worker, and the step of wake_each publishes the stop.
//
//   move_odd_events_, become_sleepy_
//                       A seq_cst fence of the same thread stands beside each of these
//                       operations.
//   wake_each           Its first step and its fence each give the read of the bits an
//                       acquire order, so one of the two is enough.
//   the counts of the searchers
//                       One worker reads no count of a different one.
//   operator()          The read of the counter in the spin before a sleep only ends the
//                       spin (spin_before_park_).  The worker then searches again, and that
//                       search has the acquire order.
//
// The large size does the same check with two workers beside a poster and at most one
// preemption.  Each operation of this list that those programs reach stays in the list, and
// the seq_cst fence of wake_for_left_jobs is necessary there.  So the list holds for one
// worker, and for two workers within that bound.  It is a question for a person and no
// permission.
constexpr ::fixy::TextView kQuestions{"wake_for_left_jobs: load acquire: relaxed\n"
                                      "wake_each: read-modify-write acq_rel: release\n"
                                      "wake_each: fence seq_cst: acq_rel, acquire, release, no fence\n"
                                      "search_and_park_: read-modify-write acq_rel: acquire, release, relaxed\n"
                                      "operator(): load acquire: relaxed\n"
                                      "leave_searching_: read-modify-write acq_rel: acquire, release, relaxed\n"
                                      "move_odd_events_: load acquire: relaxed\n"
                                      "move_odd_events_: cas seq_cst: acq_rel, acquire, release, relaxed\n"
                                      "move_odd_events_: load acquire: relaxed\n"
                                      "become_sleepy_: load acquire: relaxed\n"
                                      "become_sleepy_: cas seq_cst: acq_rel, acquire, release, relaxed\n"
                                      "become_sleepy_: load acquire: relaxed\n"
                                      "try_mark_sleeping_: load acquire: relaxed\n"
                                      "try_mark_sleeping_: cas seq_cst: acq_rel, release\n"
                                      "try_mark_sleeping_: load acquire: relaxed\n"
                                      "park_: read-modify-write acq_rel: acquire, release, relaxed\n"};
// The same list for two workers.  They call no wake_each.
constexpr ::fixy::TextView kQuestionsOfTwoWorkers{
    "wake_for_left_jobs: load acquire: relaxed\n"
    "search_and_park_: read-modify-write acq_rel: acquire, release, relaxed\n"
    "operator(): load acquire: relaxed\n"
    "leave_searching_: read-modify-write acq_rel: acquire, release, relaxed\n"
    "move_odd_events_: load acquire: relaxed\n"
    "move_odd_events_: cas seq_cst: acq_rel, acquire, release, relaxed\n"
    "move_odd_events_: load acquire: relaxed\n"
    "become_sleepy_: load acquire: relaxed\n"
    "become_sleepy_: cas seq_cst: acq_rel, acquire, release, relaxed\n"
    "become_sleepy_: load acquire: relaxed\n"
    "try_mark_sleeping_: load acquire: relaxed\n"
    "try_mark_sleeping_: cas seq_cst: acq_rel, release\n"
    "try_mark_sleeping_: load acquire: relaxed\n"
    "park_: read-modify-write acq_rel: acquire, release, relaxed\n"};

// The sizes for a person.  The command is
//
//   test_model_sleep_roster large
//
// It does the check of the orders for two workers, and then it takes a bound of 2 and of 3
// preemptions, and two posters with no bound.  Its result of 2026-12-22: no failure, and
// the orders of kQuestionsOfTwoWorkers.
//   the orders           28954 to 46946 executions for each weaker order
//   two posts            1171014 executions, and 36689477 with a bound of 3
//   a post of two jobs   629120 executions, and 18008635 with a bound of 3
//   two posters          4094 executions
// The part up to the bound of 2 takes 4 minutes of one core, and the rest 84 minutes.
//
// The bound of 2 is necessary for one rule.  With a roster that clears the mark posted in
// a step after the one that puts the worker to sleep (try_mark_sleeping_), two posts fail
// with two preemptions, and with one preemption they do not.
void run_each_program_of_two(model::Run run) noexcept {
    if (run.pick(2) == 0) return run_two_posts<LeftJobs::wake_a_sleeper>(run);
    run_post_of_two(run);
}
void check_two_workers() noexcept {
    expect_orders("SleepRoster.h", kQuestionsOfTwoWorkers, run_each_program_of_two,
                  {.preemptions = 1, .idle_pauses = 4, .is_counter_still = true});
    for (std::uint32_t bound = 2; bound <= 3; ++bound) {
        model::Limits const limits{
            .executions = 1000000000, .preemptions = bound, .idle_pauses = 4, .is_counter_still = true};
        expect_success("two posts", run_two_posts<LeftJobs::wake_a_sleeper>, limits);
        expect_success("a post of two jobs", run_post_of_two, limits);
    }
}

}  // namespace

int main() {
    // The first count of a process registers its hooks for a fork.  The state at the start
    // of each execution then holds them.
    ::foundation::ShardedTally const warm_up{};
    warm_up.add(1);
    // The rounds of a search before a sleep are a spin with a count.  Only its first pause
    // follows an operation, so one pause for each time that the worker searches is enough.
    constexpr model::Limits kRounds{.idle_pauses = 4, .is_counter_still = true};
    // Two workers beside a poster have too many executions, so their search has a bound.  A
    // green answer holds for the executions with at most one preemption.
    constexpr model::Limits kOnePreemption{.preemptions = 1, .idle_pauses = 4, .is_counter_still = true};
    if (is_large_run()) {
        check_two_workers();
        constexpr model::Limits kLarge{.executions = 1000000000, .idle_pauses = 4, .is_counter_still = true};
        expect_success("two posters", run_two_posters, kLarge);
        return 0;
    }
    expect_success("one job", run_one_job, kRounds);
    expect_success("a named wake", run_named_wake, kRounds);
    expect_success("a stop", run_stop, kRounds);
    expect_success("two posts", run_two_posts<LeftJobs::wake_a_sleeper>, kOnePreemption);
    expect_failure("two posts with a job that a worker leaves", "no thread can take a step",
                   run_two_posts<LeftJobs::leave>, kOnePreemption);
    expect_orders("SleepRoster.h", kQuestions, run_each_program, kRounds);
    return 0;
}
