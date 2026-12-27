// The memory orders of fixy/concurrent/SleepRoster.h that the programs of
// SleepRosterPrograms.h need, one order at a time.
//
// The search takes each order of the header, puts each weaker order in its place, and
// runs the programs again.  A weaker order with no failure is a question for a person.

#include "SleepRosterPrograms.h"

#include <foundation/Sharded.h>

namespace {

namespace model = crucible::test::model;
using namespace crucible::test::model::roster;
using model::expect_orders;
using model::is_large_run;
using model::is_part_run;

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
//   spin_before_park_   The read of the counter in the spin before a sleep only ends the
//                       spin.  The worker then searches again, and that search has the
//                       acquire order.
//
// The large size does the same check with two workers beside a poster and at most one
// preemption.  Each operation of this list that those programs reach stays in the list, and
// the seq_cst fence of wake_for_left_jobs is necessary there.  So the list holds for one
// worker, and for two workers within that bound.  It is a question for a person and no
// permission.
//
// The check of all orders takes too long for one test.  So the test takes the functions of
// the header before kFirstOfLastOrders, and its part last_orders takes the rest.
constexpr ::fixy::TextView kFirstOfLastOrders{"become_sleepy_"};
constexpr ::fixy::TextView kFirstQuestions{"wake_for_left_jobs: load acquire: relaxed\n"
                                           "wake_each: read-modify-write acq_rel: release\n"
                                           "wake_each: fence seq_cst: acq_rel, acquire, release, no fence\n"
                                           "search_and_park_: read-modify-write acq_rel: acquire, release, relaxed\n"
                                           "spin_before_park_: load acquire: relaxed\n"
                                           "leave_searching_: read-modify-write acq_rel: acquire, release, relaxed\n"
                                           "move_odd_events_: load acquire: relaxed\n"
                                           "move_odd_events_: cas seq_cst: acq_rel, acquire, release, relaxed\n"
                                           "move_odd_events_: load acquire: relaxed\n"};
constexpr ::fixy::TextView kLastQuestions{"become_sleepy_: load acquire: relaxed\n"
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
    "spin_before_park_: load acquire: relaxed\n"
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

void run_each_program_of_two(model::Run run) noexcept {
    if (run.pick(2) == 0) return run_two_posts<LeftJobs::wake_a_sleeper>(run);
    run_post_of_two(run);
}

}  // namespace

int main() {
    // The first count of a process registers its hooks for a fork.  The state at the start
    // of each execution then holds them.
    ::foundation::ShardedTally const warm_up{};
    warm_up.add(1);
    // The size for a person, with the command `test_model_sleep_roster_orders large`.  Its
    // result of 2026-12-22: the orders of kQuestionsOfTwoWorkers, with 28954 to 46946
    // executions for each weaker order.
    if (is_large_run()) {
        expect_orders("SleepRoster.h", kQuestionsOfTwoWorkers, run_each_program_of_two, kOnePreemption);
        return 0;
    }
    if (is_part_run("last_orders")) {
        expect_orders("SleepRoster.h", kLastQuestions, run_each_program, kRounds, {.from = kFirstOfLastOrders});
        return 0;
    }
    expect_orders("SleepRoster.h", kFirstQuestions, run_each_program, kRounds, {.until = kFirstOfLastOrders});
    return 0;
}
