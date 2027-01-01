// No ticket of a call waits in a mailbox while a worker of the pool sleeps, in the
// executions of some small programs.
//
// The programs use the mailbox of fixy/concurrent/RangeCall.h and the roster of
// fixy/concurrent/SleepRoster.h.  A pool starts threads, which the model checker does not
// model, so the programs take the steps of a caller and of a worker themselves, in the
// order of post_tickets_, wake_for_tickets_, help_until_, wake_for_a_left_ticket_ and
// start_run_ of fixy/concurrent/WorkerPool.h.  So a change of these functions needs the same change
// here.
//
// A worker that took a ticket is busy for ever, because no rule of the pool can count on
// the end of a job.  Each program has a ticket for each worker that is not busy at its
// start.  So a ticket that nobody takes leaves a worker that sleeps, and that is a failure
// of the search.  A program can leave out one rule of the pool, and the search then finds
// the ticket that waits.

#include "Litmus.h"
#include "Runtime.h"

#include <fixy/Core.h>
#include <fixy/Ctx.h>
#include <fixy/concurrent/RangeCall.h>
#include <fixy/concurrent/SleepRoster.h>
#include <fixy/os/Futex.h>
#include <foundation/Sharded.h>
#include <foundation/core/Atomic.h>
#include <foundation/core/SharedRow.h>
#include <foundation/effects/Ctx.h>

#include <cstddef>
#include <cstdint>
#include <utility>

namespace {

namespace model = crucible::test::model;
namespace eff = ::foundation::effects;
namespace core = ::foundation::core;
namespace cc = ::fixy::concurrent;
using cc::PostedJobs;
using cc::RosterWorker;
using cc::SearchReach;
using cc::Ticket;
using model::expect_failure;
using model::expect_success;
using model::is_large_run;
using model::is_part_run;

constexpr ::fixy::BgLoadCtx kContext{eff::testing::bg()};
constexpr eff::cap::Nondet kSnapshot = eff::testing::test().nondet;

[[nodiscard]] ::fixy::futex::FutexKey futex_key() noexcept {
    return ::fixy::mint_grant_key<::fixy::atom::syscall::SyscallId::futex>(kContext);
}

// The rule that a program leaves out (the tickets of others of
// fixy/concurrent/WorkerPool.h).
enum class Missing : std::uint8_t {
    none,
    // A wide search looks at the mailbox of each other worker, and a caller wakes a
    // sleeper for a ticket of a busy worker.
    tickets_of_others,
    // A worker that set its mark reads its mailbox one more time.
    second_read,
    // A worker looks for a ticket that it leaves, after a wide search that found one and
    // after a search of its own mailbox in the spin before a sleep.
    look_after_a_find,
    // The same look after the search in the spin only.
    look_after_the_spin,
    // A caller that read the count of the sleepers runs a fence before it reads a mark.
    // No processor of x86-64 or aarch64 shows the ticket that waits with no such fence,
    // and the rules of C++ permit it.
    second_fence,
};

// MemberCpus of fixy/concurrent/WorkerPool.h, whose header this file does not compile.
enum class MemberCpus : std::uint8_t {
    shared,
    one_each,
};

constexpr std::uint32_t kWorkers = 3;
constexpr ::fixy::FixedArray<cc::WorkerPlace, kWorkers> kPlaces{};

template <Missing Rule>
class Hall final {
public:
    // A pool whose members share a CPU, and one whose members have a CPU each.  This is the first
    // choice of each program, and the two halves of a search have nearly the same size.
    explicit Hall(model::Run run) noexcept
        : cpus_{run.pick(2) == 0 ? MemberCpus::shared : MemberCpus::one_each},
          roster_{kPlaces.view(), model::pick_spin_budget(run)} {}

    // A call with one ticket for the worker that its map names.
    void call(std::uint32_t caller, std::uint32_t named) noexcept {
        Ticket const ticket = Ticket::of(kWorkers + caller, 0, 1);
        if (!mailbox_(named).try_post(ticket)) return;
        if (!roster_.announce_jobs()) return;
        if constexpr (Rule != Missing::second_fence) core::fence_seq_cst();
        if (roster_.wake_sleeper(futex_key(), RosterWorker{named})) return;
        if constexpr (Rule == Missing::tickets_of_others) return;
        if (mailbox_(named).is_marked_running() && mailbox_(named).holds(ticket)) wake_one_near_(named);
    }

    // A worker that takes work of a different kind.
    void start_run(std::uint32_t worker) noexcept {
        mailbox_(worker).mark_running();
        core::fence_seq_cst();
        if constexpr (Rule == Missing::second_read) return;
        if (mailbox_(worker).has_ticket()) wake_one_near_(worker);
    }

    // A worker with no work, up to its first ticket.
    void serve(std::uint32_t worker) noexcept {
        auto seat = roster_.claim_seat(RosterWorker{worker});
        SearchReach last_reach = SearchReach::near;
        auto const search = [this, worker, &last_reach](SearchReach reach) noexcept {
            last_reach = reach;
            return search_(worker, reach);
        };
        static_cast<void>(seat.find_work(kContext, search));
        bool const is_after_the_spin = last_reach == SearchReach::own && Rule != Missing::look_after_the_spin;
        bool const has_look = last_reach == SearchReach::wide || is_after_the_spin;
        if (Rule != Missing::look_after_a_find && has_look) wake_for_a_left_ticket_(worker);
        start_run(worker);
        std::move(seat).release();
    }

private:
    [[nodiscard]] cc::Mailbox& mailbox_(std::uint32_t worker) noexcept {
        return mailboxes_.at(::fixy::Index<kWorkers>::check(worker).expect("a worker has a mailbox"));
    }
    void wake_one_near_(std::uint32_t worker) noexcept {
        roster_.wake_sleepers(futex_key(), RosterWorker{worker}, PostedJobs{1});
    }

    // The own mailbox first, then each other one with the wide reach.  A near search can
    // leave out each place, and here it does, so the rounds before a sleep add no step.
    [[nodiscard]] ::fixy::Option<Ticket> search_(std::uint32_t worker, SearchReach reach) noexcept {
        if (reach == SearchReach::near) return ::fixy::none;
        bool const is_of_own = reach == SearchReach::own || Rule == Missing::tickets_of_others;
        std::uint32_t const mailboxes = is_of_own ? 1 : kWorkers;
        for (std::uint32_t step = 0; step < mailboxes; ++step) {
            ::fixy::Option<Ticket> ticket = mailbox_((worker + step) % kWorkers).take();
            if (ticket.is_some()) return ticket;
        }
        return ::fixy::none;
    }

    void wake_for_a_left_ticket_(std::uint32_t member) noexcept {
        if (roster_.counts(kSnapshot).sleeping == 0) return;
        for (std::uint32_t worker = 0; worker < kWorkers; ++worker) {
            cc::Mailbox const& mailbox = mailbox_(worker);
            bool const needs_another = cpus_ == MemberCpus::shared || mailbox.is_marked_running();
            if (needs_another && mailbox.has_ticket() && !roster_.is_waking(RosterWorker{worker}, kSnapshot)) {
                wake_one_near_(member);
                return;
            }
        }
    }

    MemberCpus const cpus_;
    // A pool with many workers has no spin before a sleep, and a smaller one has it.
    cc::SleepRoster<kWorkers> roster_;
    core::SharedRow<cc::Mailbox, kWorkers> mailboxes_{};
};

// Worker 0 is busy, and a call names it.  Worker 1 has no work.
template <Missing Rule>
void run_call_to_a_busy_worker(model::Run run) noexcept {
    Hall<Rule> hall{run};
    hall.start_run(0);
    run.threads([&]() noexcept { hall.serve(1); }, [&]() noexcept { hall.call(0, 0); });
}

// The same, and worker 0 takes its work at the time of the call.
template <Missing Rule>
void run_call_beside_a_start(model::Run run) noexcept {
    Hall<Rule> hall{run};
    run.threads([&]() noexcept { hall.serve(1); }, [&]() noexcept { hall.start_run(0); },
                [&]() noexcept { hall.call(0, 0); });
}

// Worker 0 is busy.  The first call names it, so it wakes worker 1 or worker 2 for its
// ticket.  The second call names worker 1, which can be on its way to the first ticket.
template <Missing Rule>
void run_two_calls(model::Run run) noexcept {
    Hall<Rule> hall{run};
    hall.start_run(0);
    run.threads([&]() noexcept { hall.serve(1); }, [&]() noexcept { hall.serve(2); },
                [&]() noexcept {
                    hall.call(0, 0);
                    hall.call(1, 1);
                });
}

// The sizes for a person.  The command is
//
//   test_model_pool_tickets large
//
// It takes a bound of 2 and then of 3 preemptions.  Its result of 2026-12-31, in 90 minutes
// of one core: no failure in the four searches that ended.
//   bound 2, a call beside a start                    93640 executions
//   bound 2, two calls                                4267749 executions
//   bound 2, two calls, with no look after the spin   4267269 executions
//   bound 3, a call beside a start                    1721194 executions
// The two searches of two calls with the bound of 3 did not end in that time, so they
// have no result.
//
// So no program here needs the look after the spin.  A worker spins only after a wide
// search, which sees each ticket that stood before it, and a later call wakes a sleeper by
// itself.  This is a question for a person and no permission to remove the look, because
// the programs are small and the search has a bound.
void check_large_programs() noexcept {
    for (std::uint32_t bound = 2; bound <= 3; ++bound) {
        model::Limits const limits{
            .executions = 1000000000, .preemptions = bound, .idle_pauses = 4, .is_counter_still = true};
        expect_success("a call beside a start", run_call_beside_a_start<Missing::none>, limits);
        expect_success("two calls", run_two_calls<Missing::none>, limits);
        expect_success("two calls, with no look after the spin", run_two_calls<Missing::look_after_the_spin>, limits);
    }
}

}  // namespace

int main() {
    // The first count of a process registers its hooks for a fork.  The state at the start
    // of each execution then holds them.
    ::foundation::ShardedTally const warm_up{};
    warm_up.add(1);
    constexpr ::fixy::TextView kWaits{"no thread can take a step"};
    constexpr model::Limits kRounds{.idle_pauses = 4, .is_counter_still = true};
    // Three threads have too many executions, so their search has a bound.  A green answer
    // holds for the executions with at most so many preemptions.
    constexpr model::Limits kOnePreemption{.preemptions = 1, .idle_pauses = 4, .is_counter_still = true};
    if (is_large_run()) {
        check_large_programs();
        return 0;
    }
    // The one long search splits by its first choice, the CPUs of the members.
    if (is_part_run("two_calls")) {
        model::Limits limits = kOnePreemption;
        limits.part = model::search_part_of_run();
        expect_success("two calls", run_two_calls<Missing::none>, limits);
        return 0;
    }
    expect_success("a call to a busy worker", run_call_to_a_busy_worker<Missing::none>, kRounds);
    expect_failure("a call to a busy worker, with no look at the mailboxes of others", kWaits,
                   run_call_to_a_busy_worker<Missing::tickets_of_others>, kRounds);
    expect_success("a call beside a start", run_call_beside_a_start<Missing::none>, kOnePreemption);
    expect_failure("a call beside a start, with no second read", kWaits, run_call_beside_a_start<Missing::second_read>,
                   kOnePreemption);
    expect_failure("a call beside a start, with no second fence", kWaits,
                   run_call_beside_a_start<Missing::second_fence>, kOnePreemption);
    expect_failure("two calls, with no look after a find", kWaits, run_two_calls<Missing::look_after_a_find>,
                   kOnePreemption);
    return 0;
}
