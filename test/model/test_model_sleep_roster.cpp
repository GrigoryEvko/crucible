// No job waits beside a worker of the roster of fixy/concurrent/SleepRoster.h that
// sleeps, in each execution of the small programs of SleepRosterPrograms.h.
//
// test_model_sleep_roster_orders.cpp has the check of the memory orders of the roster.

#include "SleepRosterPrograms.h"

#include <foundation/Sharded.h>

#include <cstdint>

namespace {

namespace model = crucible::test::model;
using namespace crucible::test::model::roster;
using model::expect_failure;
using model::expect_success;
using model::is_large_run;

// One worker, and two posters with one job each.
void run_two_posters(model::Run run) noexcept {
    Pool pool{run, 1};
    auto post = [&]() noexcept { pool.post(1); };
    run.threads([&]() noexcept { pool.run_worker(0); }, post, post);
}

// The sizes for a person.  The command is
//
//   test_model_sleep_roster large
//
// It takes a bound of 2 and of 3 preemptions, and two posters with no bound.  Its result of
// 2026-12-22: no failure.
//   two posts            1171014 executions, and 36689477 with a bound of 3
//   a post of two jobs   629120 executions, and 18008635 with a bound of 3
//   two posters          4094 executions
//
// The bound of 2 is necessary for one rule.  With a roster that clears the mark posted in
// a step after the one that puts the worker to sleep (try_mark_sleeping_), two posts fail
// with two preemptions, and with one preemption they do not.
void check_large_sizes() noexcept {
    for (std::uint32_t bound = 2; bound <= 3; ++bound) {
        model::Limits const limits{
            .executions = 1000000000, .preemptions = bound, .idle_pauses = 4, .is_counter_still = true};
        expect_success("two posts", run_two_posts<LeftJobs::wake_a_sleeper>, limits);
        expect_success("a post of two jobs", run_post_of_two, limits);
    }
    constexpr model::Limits kLarge{.executions = 1000000000, .idle_pauses = 4, .is_counter_still = true};
    expect_success("two posters", run_two_posters, kLarge);
}

}  // namespace

int main() {
    // The first count of a process registers its hooks for a fork.  The state at the start
    // of each execution then holds them.
    ::foundation::ShardedTally const warm_up{};
    warm_up.add(1);
    if (is_large_run()) {
        check_large_sizes();
        return 0;
    }
    expect_success("one job", run_one_job, kRounds);
    expect_success("a named wake", run_named_wake, kRounds);
    expect_success("a stop", run_stop, kRounds);
    expect_success("two posts", run_two_posts<LeftJobs::wake_a_sleeper>, kOnePreemption);
    expect_failure("two posts with a job that a worker leaves", "no thread can take a step",
                   run_two_posts<LeftJobs::leave>, kOnePreemption);
    return 0;
}
