#pragma once

// The sleep and the wake of the workers of a pool: a worker with no work
// searches, then parks on a slot of its own, and a post of work wakes the
// parked workers that its jobs need, near the poster.  The protocol is the
// sleep of rayon (RFC 5, rayon-core/src/sleep), with the wake of a sleeper of
// the group of the poster first.
//
// State
//   One word on its own cache line holds three counts and one mark:
//     searching  the workers that look for work, bits 0 to 9
//     sleeping   the workers that park or are about to park, bits 10 to 19
//     posted     the mark of a job that can wait beside a sleeper, bit 20 (the
//                end of a search)
//     events     the job event counter, bits 21 to 63
//   A roster holds at most 1023 workers, so each count fits its 10 bits.  The
//   events counter wraps, and only its change and its parity count.
//
// Seats
//   Each worker parks on a slot of its own, and a wake marks one slot, so
//   two threads that park on one slot can lose a wake.  claim_seat(worker)
//   gives the seat of a worker, the one right to search and park on its
//   slot, and find_work is a door of the seat only.  A second live seat of
//   one worker ends the process.  A seat is linear: release() gives the
//   slot back, so the next claim of the worker takes the seat again, and a
//   drop keeps the slot for the life of the roster.  A move leaves the
//   source empty, and each door of an empty seat ends the process.  A waker
//   needs no seat: post and wake_one name a worker by its index.
//
// Worker
//   seat.find_work(ctx, search) enters the searching count and calls search
//   with the reach of each round until it gives a value (the reach).  The
//   context owns Alloc, the capability of the flush of step 5:
//     1. kRoundsUntilSleepy rounds of search, with a spin pause after each.
//     2. The worker becomes sleepy: it reads the events counter, and an even
//        counter becomes odd, so a post sees that a worker watches it.
//     3. One more round of search, with the wide reach.  When it finds no
//        work, the worker spins for the budget of the roster (the spin).
//     4. The worker marks its slot sleeping, sets its bit in the sleeper map,
//        and moves itself from searching to sleeping with one CAS of the
//        state, which holds only while the counter holds the value of step
//        2.  A counter that moved means a post since step 2: the worker
//        clears its bit and searches again from step 1.
//     5. The worker posts the open envelopes of the outbox of its heap
//        (foundation/alloc/Outbox.h), so no remote free waits in the outbox
//        while it sleeps.  It parks on the futex word of its slot until a
//        wake marks the slot notified.  It then clears its bit, moves itself
//        from sleeping to searching, and searches again from step 1.
//   A value of search ends the call, and the worker leaves the searching
//   count.
//
// Spin
//   A park and its wake cost the worker the wake time of the host, and they
//   cost the poster a system call.  So a worker that parks between two calls
//   that follow each other starts each call late.  After the search of step 3,
//   the worker spins for the spin of a wait budget, which the constructor
//   takes: about the time of one wake (the measured rule of
//   foundation/os/WaitBudget.h).
//   So a wait costs at most two times the best choice, for each time to the
//   next post: a post inside the budget finds the worker awake, and a worker
//   that parks spun for no longer than its wake takes.
//
//   A pool takes the budget of the process, with a cap.  Its wake time is the
//   measure of the host profile, else the measure of an earlier probe
//   (fixy/os/WakeProbe.h), else a time that depends on the CPUs of its members
//   (park_budget_of_ of fixy/concurrent/WorkerPool.h).  The share of the time
//   that the hypervisor takes shortens the spin, and the spin ends at once at
//   the sign that the worker lost its core.
//
//   With the zero budget the worker goes from the search of step 3 to the CAS of
//   step 4.  It makes no search of the own reach and no more read of the
//   counter.  A pool gives its roster this budget past a count of workers
//   (kMostSpinningWorkers of fixy/concurrent/WorkerPool.h).
//
//   A worker can have a reason to stay awake that its search does not give: the
//   call that it left still runs on other members, and its caller makes the next
//   call right after it (StayReason).  Then the worker stays before the spin,
//   until the reason ends, for at most a second budget of the constructor.  It
//   sees a post and its own work as in the spin, and it asks for the reason at
//   growing gaps, because each member that ends writes the line of the answer.  A
//   worker whose reason ended spins as above, so the next call finds it awake.
//   One whose reason holds past the budget parks with no spin.  Each search has
//   one stay at most.  With the zero budget no worker stays.
//
//   The spin does not look at the load of the host.  A process that computes on
//   the same cores loses no time to the spin that a bench can see.  The cost for
//   a virtual machine that shares the core of the host is not measured: only
//   the share of the steal and the sign of a lost core bound it.
//
//   The spin reads the events counter and calls search with SearchReach::own.
//   So it reads no line that another worker writes for its own work.  It ends
//   when the search finds work or when the counter moved, and then the worker
//   searches again from step 1.
//
//   For the order of the steps, the spin is only a slow step between the search
//   of step 3 and the CAS of step 4.  The CAS holds only while the counter
//   holds the value of step 2, so a post in the spin makes it fail, as a post
//   in any delay of that place does.  The worker counts as a searcher in the
//   spin.  A post that relies on it moves the counter, so the worker searches
//   for the job at once.
//
// Reach
//   A search takes its reach, SearchReach::own, SearchReach::near or
//   SearchReach::wide.  A search of the own reach looks only at the places that
//   others write for this worker alone, such as its mailbox and the end of its
//   wait.  A search of the wide reach must look at each place that can hold work
//   for the worker.  A search of the near reach can leave out a place that costs
//   more, such as a cache line that another worker spins on.  The round of
//   step 3 has the wide reach, so the proof of the order holds for each
//   place of the wide search.  A post can wake a worker, or make its CAS of
//   step 4 fail, for work in such a place.  So the first round of step 1
//   after a park and after a failed CAS has the wide reach.  Each other round
//   has the near reach, because a worker that ends one job most often finds
//   the next one near.
//
// Post
//   post(ctx, poster, jobs, before) runs after the caller published its jobs,
//   such as a push into a deque, with the state of the queue of the poster
//   before the push.  It runs a seq_cst fence, and an odd events counter
//   becomes even, so each sleepy worker fails its CAS of step 4.  The count
//   of its wakes is the rule of new_jobs of rayon (wakes_of_post): when the
//   queue held work before the push, the searchers did not take that work,
//   so each job wakes a sleeper.  Else only the jobs past the searchers wake
//   sleepers.  A searcher that lost its CPU takes no job, so a count of
//   searchers never keeps a full queue from a sleeper.  Each wake claims one
//   bit of the sleeper map and wakes that slot: first in the group of the
//   poster, then in its node, then in the roster.  A worker that splits a
//   range posts the half that it leaves, so the wakes of a parallel loop
//   double in each round.
//
// Wake of one slot
//   wake_one(ctx, worker) runs after the caller published an event that one
//   worker waits for, such as the open of the latch of a join that the
//   worker waits on in its search.  It runs a seq_cst fence and moves an odd
//   events counter, as a post does.  When the state then counts no sleeper,
//   the call ends.  Else it claims the bit of that worker and wakes its slot
//   when the bit was set.
//
//   A caller that published a job for each of some workers that it names
//   takes the two steps apart: announce_jobs() one time after the last job,
//   and wake_sleeper(key, worker) for each named worker when it gave true.
//   wake_sleeper gives false for a worker that does not sleep.  Such a worker
//   can search already, or it can be busy with a job for a long time.
//
// End of a search
//   A post into an empty queue wakes no sleeper for a job that a searcher can
//   take.  But the searcher can find other work first, such as the job of
//   another post that counted the same searcher.  So a worker that ended a
//   search calls wake_for_left_jobs(key, worker, count_left).  When a worker
//   sleeps and none searches, the call runs a seq_cst fence and looks at the
//   queues.  It wakes one sleeper for each job that waits, at most
//   kMostWakesOfASearch of them, and each woken worker goes on in the same way.
//   The post ran its fence after its push and before its read of the state.  So
//   it counted no searcher and woke a sleeper, or the last worker that leaves
//   the search sees the job.  Thus no job waits while a worker sleeps and no
//   worker searches.  A searcher that lost its CPU still counts, so a job that
//   relies on it waits until it runs again or until the next post.
//
//   A look reads the lines of each queue, so the mark posted says when one is
//   of use.  A post beside a sleeper sets the mark, and each later post finds
//   it set and writes nothing for it.  A worker that goes to sleep clears it in
//   the CAS of step 4: its search of step 3 found no job, and a post since then
//   makes the CAS fail.  Loops that post no job, such as the calls of ranges of
//   a pool, leave the mark clear, and then the end of a search costs one load.
//
//   rayon wakes up to two sleepers when a searcher finds work, and it does not
//   look at the queues (work_found of rayon-core/src/sleep).  This roster
//   looks, so it wakes a worker only for a job that waits, and a small loop on
//   a large host does not wake each worker in a chain.
//
// Order
//   A post publishes its work, runs a seq_cst fence and reads the state.  A
//   worker changes the state with a seq_cst CAS in step 2 and runs a fence
//   before its search of step 3.  So the post reads the sleepy counter and
//   moves it, or the search of step 3 finds the work.  A worker in step 4 sets
//   its bit before its CAS, so a post that reads its sleeping count finds its
//   bit.  The waker claims a bit with fetch_and, so one post wakes one slot,
//   and two posts never claim one bit.  A claim of the bit of a worker that
//   failed its CAS in step 4 wakes a worker that searches already.  No wake is
//   lost.  wake_one takes the same steps as a post, and then it claims the bit
//   of its worker.  So its worker sees the event in the search of step 3,
//   fails its CAS of step 4, or set its bit before a CAS that the move of
//   wake_one reads.  In the last case the state counts a sleeper, and the
//   claim finds the bit.
//
// Stop
//   wake_each(ctx) moves the counter and wakes each sleeper, so each worker
//   calls search again.  A pool stores its stop before the call, and its
//   search gives the stop as a value.
//
// Places
//   The constructor takes the place of each worker: its L3 group and its NUMA
//   node.  The workers of a group are next to each other, and so are the
//   workers of a node, so the near sleepers of a worker are a range of the
//   map.  The pool gives the workers in the order of the topology.
//
// Gate
//   A park blocks the thread and a wake makes a system call, so find_work,
//   post and wake_each take a context that may use the futex, or the key of
//   the futex call that such a context minted.  A pool mints the key one time
//   and holds it for its workers, as ParkWord holds it for a notifier.  The
//   foreground context owns no Block, so it cannot park or post, and it mints
//   no key.  The protocol changes only which worker runs a task and when, so
//   no value depends on it.

#include <fixy/os/Futex.h>
#include <foundation/ChannelBinding.h>
#include <foundation/alloc/Outbox.h>
#include <foundation/Linear.h>
#include <foundation/Pinned.h>
#include <foundation/Platform.h>
#include <foundation/Sharded.h>
#include <foundation/Transfer.h>
#include <foundation/core/Array.h>
#include <foundation/core/Atomic.h>
#include <foundation/core/AtomicBitSet.h>
#include <foundation/core/Backoff.h>
#include <foundation/core/CaptureStore.h>
#include <foundation/core/Choice.h>
#include <foundation/core/DoorGates.h>
#include <foundation/core/Id.h>
#include <foundation/core/Index.h>
#include <foundation/core/Region.h>
#include <foundation/effects/Effect.h>
#include <foundation/os/SpinHint.h>
#include <foundation/os/WaitBudget.h>
#include <foundation/os/WaitEngine.h>

#include <concepts>
#include <cstddef>
#include <cstdint>
#include <utility>

namespace fixy::concurrent {

// The index of a worker in a roster.
using RosterWorker = ::foundation::core::Id<struct RosterWorkerTag, std::uint32_t>;

// The L3 group and the NUMA node of a worker, as positions that the pool
// gives (the places).
using PlaceGroup = ::foundation::core::Id<struct PlaceGroupTag, std::uint16_t>;
using PlaceNode = ::foundation::core::Id<struct PlaceNodeTag, std::uint16_t>;

struct WorkerPlace {
    PlaceGroup group{0};
    PlaceNode node{0};
};

// The count of the jobs that one post publishes, at least one (the post).
using PostedJobs = ::foundation::core::Id<struct PostedJobsTag, std::uint32_t>;

// The queue of the poster before its push (the post): empty, or holding work
// that no worker took.
enum class QueueBefore : std::uint8_t {
    empty = 0,
    holding = 1,
};

// The count of the sleepers that one post wakes (the post): each job, up to
// the sleepers, when the queue of the poster held work before its push,
// because the workers that search did not take that work.  Else each job
// past the searchers, up to the sleepers.  A searcher that lost its CPU
// takes no job, so a count of searchers never stands for each job of a
// queue.  This is the rule of new_jobs of the sleep of rayon.
[[nodiscard]] constexpr std::uint32_t wakes_of_post(PostedJobs jobs, QueueBefore before, std::uint32_t searching,
                                                    std::uint32_t sleeping) noexcept {
    std::uint32_t const count = jobs.raw();
    if (before == QueueBefore::holding) return count < sleeping ? count : sleeping;
    if (searching >= count) return 0;
    return count - searching < sleeping ? count - searching : sleeping;
}

// A snapshot of the counts of a roster.  The counts change with the threads.
struct RosterCounts {
    std::uint32_t searching = 0;
    std::uint32_t sleeping = 0;
};

// The reach of one search of a worker (the reach): the places that others
// write for this worker alone, the places where the worker finds its next job
// most often, or each place that can hold work for it.
enum class SearchReach : std::uint8_t {
    near = 0,
    wide = 1,
    own = 2,
};

// A search of a worker: it takes its reach and gives an Option, whose value
// ends find_work.
template <class Search>
concept WorkSearch = requires(Search& search, SearchReach reach) {
    { search(reach) } noexcept;
    { search(reach).is_some() } -> std::same_as<bool>;
};

// A reason of a worker to stay awake, which holds while the call gives true (the spin).
template <class Reason>
concept StayReason = ::foundation::linear::LentNothrowCall<Reason const&>
                  && std::same_as<::foundation::linear::lent_result_t<Reason const&>, bool>;

namespace detail {

// The reason of a worker that never stays.
struct NoStay final {
    [[nodiscard]] constexpr bool operator()() const noexcept { return false; }
};

// The turns of a stay between two questions for its reason, from 1 to 64.
struct StayTurnDomain final {};
using StayGap = ::foundation::core::Backoff<::foundation::core::unit::Count<StayTurnDomain>, 1, 64>;

// The mark of a search whose captures find_work does not ask.  The search of a member
// of a pool reaches the pool and the frame of its own join, which hold borrows, and it
// stores no borrow of its own local there.  The caller names the mark as a template
// argument, because an empty parameter moves an inlining decision of the compiler
// (UnaskedWait of foundation/os/WaitEngine.h).  The plugin rule owners refuses this name
// outside the base.
struct UnaskedSearch final {};

}  // namespace detail

template <std::size_t MaxWorkers>
class SleepRoster : ::foundation::Pinned<SleepRoster<MaxWorkers>> {
    static_assert(MaxWorkers >= 1 && MaxWorkers <= 1023, "a count of a roster holds 10 bits");

public:
    // The rounds of search before a worker becomes sleepy (the worker).
    static constexpr std::uint32_t kRoundsUntilSleepy = 32;
    // The most wakes of one end of a search (the end of a search).  A wake is a
    // system call before the work of the worker that found it, and two wakes
    // for each woken worker reach n workers in log2(n) steps.
    static constexpr std::uint32_t kMostWakesOfASearch = 2;

    // Takes the place of each worker (the places), the budget of the spin before a
    // park and the one of a stay (the spin).  Complexity: O(n * g) for the n
    // workers and the g changes of a group or a node, for the check that the
    // workers of a group or a node are next to each other.
    SleepRoster(::foundation::core::View<WorkerPlace const> places, ::foundation::os::WaitBudget budget,
                ::foundation::os::WaitBudget stay = ::foundation::os::WaitBudget::zero()) noexcept
        : ranges_{ranges_of_(places)},
          budget_{budget},
          stay_budget_{stay},
          workers_{static_cast<std::uint32_t>(places.size())} {}

    SleepRoster(SleepRoster const&) = delete("each worker parks on the address of its slot");
    SleepRoster& operator=(SleepRoster const&) = delete("each worker parks on the address of its slot");

    // The seat of one worker: the one right to search and park on the slot
    // of the worker (the seats).  It names one slot of one roster for its
    // life.  No lifetime starts over bytes as a seat, so no bytes become a
    // second seat of a slot.
    class [[nodiscard]][[= ::foundation::linear::linear{}]][[= ::foundation::transfer::not_shareable{}]]
                       [[= ::foundation::lifetime::no_start_over_bytes{}]] Seat {
        // The roster of the claim.  A move leaves the source empty, and each
        // door of an empty seat ends the process.
        ::foundation::ChannelBinding<SleepRoster> roster_;
        RosterWorker worker_;

        Seat(SleepRoster& roster, RosterWorker worker) noexcept : roster_{bind_(roster)}, worker_{worker} {}
        // An empty seat (make_empty_seat).
        explicit Seat(SleepRoster& roster) noexcept : roster_{bind_(roster)}, worker_{0} { roster_.unbind(); }
        friend class SleepRoster;

    public:
        Seat(Seat const&) = delete("a seat is the one right of its worker to park on its slot, and a copy is a "
                                   "second");
        Seat& operator=(Seat const&) = delete("a seat names one slot of one roster for its life");
        // A move gives the slot to the target and leaves the source empty.
        [[nodiscard]] Seat(Seat&&) noexcept = default;
        Seat& operator=(Seat&&) = delete("a seat names one slot of one roster for its life");
        ~Seat() = default;

        [[nodiscard]] RosterWorker worker() const noexcept { return worker_; }

        // Searches, and parks when it finds no work, until search gives a
        // value (the worker).  The call gives that value.  The park flushes
        // the outbox of the heap of the thread, so the call takes the
        // allocation capability.  No capture of the search can keep a borrow
        // of a local of the search past one of its calls (RepeatGates of
        // foundation/core/DoorGates.h).  The form with a mark is for a pool
        // (UnaskedSearch).  It takes the key of the futex call and the tag of
        // Alloc that a context gave, as a pool holds them for its workers (the
        // gate).
        template <class Ctx, WorkSearch Search>
            requires ::fixy::futex::CtxMayUseFutex<Ctx>
                  && ::foundation::effects::CtxOwnsCapability<Ctx, ::foundation::effects::Effect::Alloc>
                  && ::foundation::core::RepeatGates<Search, SearchReach>
        [[nodiscard]] auto find_work(Ctx const& ctx, Search&& search) noexcept {
            ::foundation::linear::lend_kept(search);
            return find_work(ctx, static_cast<Search&&>(search), detail::NoStay{});
        }
        // The same with a reason of the worker to stay awake (the spin).
        template <class Ctx, WorkSearch Search, StayReason Stay>
            requires ::fixy::futex::CtxMayUseFutex<Ctx>
                  && ::foundation::effects::CtxOwnsCapability<Ctx, ::foundation::effects::Effect::Alloc>
                  && ::foundation::core::RepeatGates<Search, SearchReach>
                  && ::foundation::core::RepeatGates<Stay const&>
        [[nodiscard]] auto find_work(Ctx const& ctx, Search&& search, Stay const& stay) noexcept {
            ::foundation::linear::lend_kept(search);
            ::foundation::linear::lend_kept(stay);
            return roster_->search_and_park_(
                ::fixy::mint_grant_key<::fixy::atom::syscall::SyscallId::futex>(ctx),
                ::foundation::effects::extract_bare_from_ctx<::foundation::effects::Effect::Alloc>(ctx), worker_,
                static_cast<::foundation::core::repeat_body_t<Search, SearchReach>&>(search), stay);
        }
        template <class Ctx, WorkSearch Search>
            requires ::foundation::core::StoringRepeatBody<Search, SearchReach>
        void find_work(Ctx const&, Search&&) = delete(CRUCIBLE_WAIT_BODY_REFUSAL);
        // It also takes the reason of the member to stay awake (the spin).
        template <class Mark, WorkSearch Search, StayReason Stay = detail::NoStay>
            requires std::same_as<Mark, detail::UnaskedSearch>
        [[nodiscard]] auto find_work(::fixy::futex::FutexKey key, ::foundation::effects::cap::Alloc const& alloc,
                                     Search&& search, Stay const& stay = Stay{}) noexcept {
            ::foundation::linear::lend_kept(search);
            ::foundation::linear::lend_kept(stay);
            return roster_->search_and_park_(key, alloc, worker_, static_cast<Search&&>(search), stay);
        }

        // Gives the slot back and ends this seat (the seats), so the next
        // claim of the worker takes the seat again.  The seat is empty after
        // the call.
        void release() && noexcept {
            roster_->release_seat_(worker_);
            roster_.unbind();
        }
    };

    [[nodiscard]] std::uint32_t workers() const noexcept { return workers_; }

    // The seat of the worker (the seats).  A second live seat of one worker
    // ends the process, and so does a claim after the drop of a seat.  The
    // claim acquires each write of the last seat of the worker.  Complexity:
    // one exchange.
    [[nodiscard]] Seat claim_seat(RosterWorker worker) & noexcept {
        CRUCIBLE_PRE(worker.raw() < workers_);
        slots_.with_element(slot_of_(worker.raw()), [](ParkSlot& slot) noexcept {
            slot.seat_claim.take("a second seat of one worker of a SleepRoster.  Claim the seat of a worker one "
                                 "time, or release the seat before the next claim.");
        });
        return Seat{*this, worker};
    }
    // A seat binds its roster, so a roster that is a temporary gives no
    // seat: it ends at the end of the full expression, before a park.
    void claim_seat(RosterWorker worker) && = delete("a seat of a temporary roster dangles at the end of the full "
                                                     "expression");

    // An empty seat, which claims no slot, for a thread that never parks,
    // such as a worker of a pool that runs each job inline (the seats).  Each
    // door of it ends the process, and only the drop door ends it.
    [[nodiscard]] Seat make_empty_seat() noexcept { return Seat{*this}; }

    // After the caller published jobs: wakes the sleepers of wakes_of_post,
    // near the poster (the post).  A post from a thread that is no worker
    // gives no poster.  Complexity: one fence and one load, and a scan of the
    // sleeper map for each wake.
    template <class Ctx>
        requires ::fixy::futex::CtxMayUseFutex<Ctx>
    void post(Ctx const& ctx, ::foundation::core::Option<RosterWorker> poster, PostedJobs jobs,
              QueueBefore before) noexcept {
        post(::fixy::mint_grant_key<::fixy::atom::syscall::SyscallId::futex>(ctx), std::move(poster), jobs, before);
    }
    void post(::fixy::futex::FutexKey key, ::foundation::core::Option<RosterWorker> poster, PostedJobs jobs,
              QueueBefore before) noexcept {
        CRUCIBLE_PRE(jobs.raw() >= 1);
        ::foundation::core::fence_seq_cst();
        std::uint64_t const state = move_odd_events_(kPostedMark);
        std::uint32_t const sleeping = sleeping_of_(state);
        if (sleeping == 0) [[likely]]
            return;
        wake_some_(key, poster, wakes_of_post(jobs, before, searching_of_(state), sleeping));
    }

    // Wakes at most count sleepers near the worker, for work that is no job of
    // a post, such as a ticket of a pool that each member can take.  The caller
    // knows that a worker can miss this work, so the call reads no count of
    // the searchers.  Complexity: a scan of the sleeper map for each wake.
    void wake_sleepers(::fixy::futex::FutexKey key, RosterWorker near, PostedJobs count) noexcept {
        CRUCIBLE_PRE(near.raw() < workers_);
        wake_some_(key, ::foundation::core::Option<RosterWorker>::some(near), count.raw());
    }

    // After find_work gave the worker a value: when a job can wait, no worker
    // searches and one sleeps, wakes a sleeper near the worker for each job
    // that count_left(most) finds, at most most of them (the end of a search).
    // Complexity: one load, and the look at the queues only when the last
    // searcher left beside a sleeper and the mark posted is set.
    template <class CountLeft>
        requires requires(CountLeft const& count_left, std::uint32_t most) {
            { count_left(most) } noexcept -> std::same_as<std::uint32_t>;
        }
    void wake_for_left_jobs(::fixy::futex::FutexKey key, RosterWorker worker, CountLeft const& count_left) noexcept {
        std::uint64_t const state = state_.load_acquire();
        if ((state & kPostedMark) == 0) [[likely]]
            return;
        if (sleeping_of_(state) == 0 || searching_of_(state) != 0) return;
        ::foundation::core::fence_seq_cst();
        std::uint32_t const left = ::foundation::linear::call_lent(count_left, kMostWakesOfASearch);
        CRUCIBLE_FATAL_INVARIANT(left <= kMostWakesOfASearch);
        wake_some_(key, ::foundation::core::Option<RosterWorker>::some(worker), left);
    }

    // After the caller published the event that one worker waits for, such
    // as the open of the latch of a join: wakes that worker when it parks or
    // is about to park (the wake of one slot).  Complexity: one fence and one
    // load, one fetch_and when a worker sleeps, and a futex wake only when the
    // worker parks.
    template <class Ctx>
        requires ::fixy::futex::CtxMayUseFutex<Ctx>
    void wake_one(Ctx const& ctx, RosterWorker worker) noexcept {
        wake_one(::fixy::mint_grant_key<::fixy::atom::syscall::SyscallId::futex>(ctx), worker);
    }
    void wake_one(::fixy::futex::FutexKey key, RosterWorker worker) noexcept {
        if (announce_jobs()) static_cast<void>(wake_sleeper(key, worker));
    }

    // After the caller published a job for each of the workers that it names,
    // one time for all of them (the wake of one slot).  True when a worker
    // sleeps, so the caller calls wake_sleeper for each named worker.
    // Complexity: one fence and one load.
    [[nodiscard]] bool announce_jobs() noexcept {
        ::foundation::core::fence_seq_cst();
        return sleeping_of_(move_odd_events_()) != 0;
    }

    // Wakes the worker when it is in the sleeper map, after announce_jobs gave
    // true.  False for a worker that does not sleep.  Complexity: one
    // fetch_and, and a futex wake only when the worker parks.
    [[nodiscard]] bool wake_sleeper(::fixy::futex::FutexKey key, RosterWorker worker) noexcept {
        CRUCIBLE_PRE(worker.raw() < workers_);
        if (!sleepers_.take(worker)) return false;
        wake_slot_(key, worker.raw());
        return true;
    }

    // Moves the events counter and wakes each sleeper, so each worker calls
    // search again (the stop).  Complexity: O(n) for the n workers.
    template <class Ctx>
        requires ::fixy::futex::CtxMayUseFutex<Ctx>
    void wake_each(Ctx const& ctx) noexcept {
        wake_each(::fixy::mint_grant_key<::fixy::atom::syscall::SyscallId::futex>(ctx));
    }
    void wake_each(::fixy::futex::FutexKey key) noexcept {
        static_cast<void>(state_.fetch_add_acq_rel(2 * kEventsOne));
        ::foundation::core::fence_seq_cst();
        while (wake_in_(key, 0, workers_)) {}
    }

    // The counts of the state.  The answer changes with the threads, so the
    // read takes the bare tag of Nondet.
    [[nodiscard]] RosterCounts counts(::foundation::effects::cap::Nondet /*nondet*/) const noexcept {
        std::uint64_t const state = state_.load_acquire();
        return RosterCounts{.searching = searching_of_(state), .sleeping = sleeping_of_(state)};
    }

    // True when a waker marked the slot of the worker and the worker did not
    // run since then.  The first search of the worker after its park has the
    // wide reach (the reach).  The answer changes with the threads, so the
    // read takes the bare tag of Nondet.
    [[nodiscard]] bool is_waking(RosterWorker worker, ::foundation::effects::cap::Nondet /*nondet*/) const noexcept {
        CRUCIBLE_PRE(worker.raw() < workers_);
        return slots_.at(slot_of_(worker.raw())).word.load_acquire() == SlotState::notified;
    }

    // The futex wakes that the roster made since its construction, for a test
    // and a bench.  The read takes the bare tag of Nondet.
    [[nodiscard]] std::uint64_t count_wakes(::foundation::effects::cap::Nondet nondet) const noexcept {
        return wakes_.read(nondet);
    }

    // The budget of the spin before a park, which the constructor took (the
    // spin).
    [[nodiscard]] ::foundation::os::WaitBudget budget() const noexcept { return budget_; }

    // The budget of a stay, which the constructor took (the spin).
    [[nodiscard]] ::foundation::os::WaitBudget stay_budget() const noexcept { return stay_budget_; }

    // The workers that the sleeper map holds: each worker that marked its
    // slot sleeping and whose bit no wake claimed.  A worker that the state
    // counts as sleeping and that the map holds parks until a wake claims its
    // bit, so a test can tell a lost wake from a slow one with no clock.  The
    // read takes the bare tag of Nondet.  Complexity: O(w + k) for the w words
    // of the map and its k keys.
    [[nodiscard]] std::size_t count_marked_sleepers(::foundation::effects::cap::Nondet /*nondet*/) const noexcept {
        return sleepers_.snapshot().size();
    }

private:
    static constexpr std::uint64_t kSearchingOne = 1;
    static constexpr std::uint64_t kSleepingOne = std::uint64_t{1} << 10;
    static constexpr std::uint64_t kPostedMark = std::uint64_t{1} << 20;
    static constexpr std::uint64_t kEventsOne = std::uint64_t{1} << 21;
    static constexpr std::uint64_t kCountMask = 0x3FF;

    // The state of a slot: the worker runs, parks, or a waker marked it.
    enum class SlotState : std::uint32_t {
        awake = 0,
        sleeping = 1,
        notified = 2,
    };

    // The slot of one worker, on a cache line of its own: the state word on
    // which the worker parks, and the claim of the seat of the worker (the
    // seats).
    struct alignas(64) ParkSlot {
        ::fixy::futex::StateWord<SlotState> word{SlotState::awake};
        ::foundation::EndpointClaim seat_claim{};
        // The bytes after the claim, so the slot holds no padding byte.
        ::foundation::core::FixedArray<std::uint8_t, 59> const pad{};
    };

    // The ranges of the group and of the node of one worker in the sleeper
    // map, which the constructor writes and each post reads.
    struct WorkerRanges {
        std::uint16_t group_begin = 0;
        std::uint16_t group_end = 0;
        std::uint16_t node_begin = 0;
        std::uint16_t node_end = 0;
    };

    [[nodiscard]] static constexpr std::uint32_t searching_of_(std::uint64_t state) noexcept {
        return static_cast<std::uint32_t>(state & kCountMask);
    }
    [[nodiscard]] static constexpr std::uint32_t sleeping_of_(std::uint64_t state) noexcept {
        return static_cast<std::uint32_t>((state >> 10) & kCountMask);
    }
    [[nodiscard]] static constexpr std::uint64_t events_of_(std::uint64_t state) noexcept { return state >> 21; }

    [[nodiscard]] static ::foundation::core::Index<MaxWorkers> slot_of_(std::uint32_t index) noexcept {
        return ::foundation::core::Index<MaxWorkers>::check(index).expect("a worker of the roster has a slot");
    }

    // The ranges of each worker (the places).  The workers of a group or of a
    // node that are not next to each other end the process.
    [[nodiscard]] static ::foundation::core::FixedArray<WorkerRanges, MaxWorkers>
    ranges_of_(::foundation::core::View<WorkerPlace const> places) noexcept {
        CRUCIBLE_PRE(places.size() >= 1 && places.size() <= MaxWorkers);
        ::foundation::core::FixedArray<WorkerRanges, MaxWorkers> ranges{};
        std::uint32_t const workers = static_cast<std::uint32_t>(places.size());
        std::uint32_t index = 0;
        std::uint32_t group_begin = 0;
        std::uint32_t node_begin = 0;
        WorkerPlace before = *places.get(0).expect("a roster has a worker");
        for (WorkerPlace const place : places) {
            if (place.group != before.group) {
                CRUCIBLE_FATAL_INVARIANT(!is_group_in_prefix_(places, index, place.group));
                group_begin = index;
            }
            if (place.node != before.node) {
                CRUCIBLE_FATAL_INVARIANT(!is_node_in_prefix_(places, index, place.node));
                node_begin = index;
            }
            ranges.set(slot_of_(index), WorkerRanges{.group_begin = static_cast<std::uint16_t>(group_begin),
                                                     .node_begin = static_cast<std::uint16_t>(node_begin)});
            before = place;
            ++index;
        }
        // The end of each range is the begin of the next range, so a pass
        // backward fills the ends.
        std::uint32_t group_end = workers;
        std::uint32_t node_end = workers;
        for (std::uint32_t at = workers; at-- > 0;) {
            WorkerRanges filled = ranges.at(slot_of_(at));
            filled.group_end = static_cast<std::uint16_t>(group_end);
            filled.node_end = static_cast<std::uint16_t>(node_end);
            ranges.set(slot_of_(at), filled);
            if (filled.group_begin == at) group_end = at;
            if (filled.node_begin == at) node_end = at;
        }
        return ranges;
    }

    // True when one of the first count places has the group or the node, so
    // its workers are not next to each other.  Complexity: O(count).
    [[nodiscard]] static bool is_group_in_prefix_(::foundation::core::View<WorkerPlace const> places,
                                                  std::uint32_t count, PlaceGroup group) noexcept {
        std::uint32_t seen = 0;
        for (WorkerPlace const place : places) {
            if (seen++ == count) return false;
            if (place.group == group) return true;
        }
        return false;
    }
    [[nodiscard]] static bool is_node_in_prefix_(::foundation::core::View<WorkerPlace const> places,
                                                 std::uint32_t count, PlaceNode node) noexcept {
        std::uint32_t seen = 0;
        for (WorkerPlace const place : places) {
            if (seen++ == count) return false;
            if (place.node == node) return true;
        }
        return false;
    }

    // The binding of a seat to its roster (the seats).
    [[nodiscard]] static ::foundation::ChannelBinding<SleepRoster> bind_(SleepRoster& roster) noexcept {
        return ::foundation::ChannelBinding<SleepRoster>{roster, ::foundation::BindingKey<SleepRoster>{}};
    }

    // Gives the claim of the seat of the worker back (the seats).
    void release_seat_(RosterWorker worker) noexcept {
        slots_.with_element(slot_of_(worker.raw()), [](ParkSlot& slot) noexcept { slot.seat_claim.release(); });
    }

    // The search and the park of the worker of a seat (the worker).
    template <WorkSearch Search, StayReason Stay = detail::NoStay>
    [[nodiscard]] auto search_and_park_(::fixy::futex::FutexKey key, ::foundation::effects::cap::Alloc const& alloc,
                                        RosterWorker worker, Search&& search, Stay const& stay = Stay{}) noexcept {
        CRUCIBLE_PRE(worker.raw() < workers_);
        static_cast<void>(state_.fetch_add_acq_rel(kSearchingOne));
        SearchReach first_reach = SearchReach::near;
        bool can_stay = stay_budget_.spin_ticks().raw() != 0;
        while (true) {
            for (std::uint32_t round = 0; round < kRoundsUntilSleepy; ++round) {
                auto found = ::foundation::linear::call_lent(search, round == 0 ? first_reach : SearchReach::near);
                if (found.is_some()) return leave_searching_(static_cast<decltype(found)&&>(found));
                CRUCIBLE_SPIN_PAUSE;
            }
            std::uint64_t const sleepy = become_sleepy_();
            auto found = ::foundation::linear::call_lent(search, SearchReach::wide);
            if (found.is_some()) return leave_searching_(static_cast<decltype(found)&&>(found));
            bool has_reason = false;
            if constexpr (!std::same_as<Stay, detail::NoStay>) {
                has_reason = can_stay && ::foundation::linear::call_lent(stay);
                if (has_reason) {
                    can_stay = false;
                    found = stay_before_spin_(search, sleepy, stay);
                    if (found.is_some()) return leave_searching_(static_cast<decltype(found)&&>(found));
                    has_reason = ::foundation::linear::call_lent(stay);
                }
            }
            if (!has_reason && budget_.spin_ticks().raw() != 0) {
                found = spin_before_park_(search, sleepy);
                if (found.is_some()) return leave_searching_(static_cast<decltype(found)&&>(found));
            }
            if (try_mark_sleeping_(worker, sleepy)) park_(key, worker, ::foundation::alloc::flush_thread_outbox(alloc));
            first_reach = SearchReach::wide;
        }
    }

    // The spin of a worker before its park (the spin): it waits for the budget
    // until a post moves the events counter past sleepy, or until a search of
    // the own reach finds work, and it gives that work or no value.
    template <WorkSearch Search>
    [[nodiscard]] auto spin_before_park_(Search& search, std::uint64_t sleepy) const noexcept {
        auto found = ::foundation::linear::call_lent(search, SearchReach::own);
        auto has_cause = [this, &search, &found, sleepy]() noexcept {
            if (found.is_some() || events_of_(state_.load_acquire()) != sleepy) return true;
            found = ::foundation::linear::call_lent(search, SearchReach::own);
            return found.is_some();
        };
        auto give_up = []() noexcept { return ::foundation::os::ParkOutcome::gave_up; };
        static_cast<void>(::foundation::os::detail::UnaskedWait::spin_then_park(budget_, has_cause, give_up));
        return found;
    }

    // The stay of a worker (the spin): it waits for the budget of a stay as
    // spin_before_park_ does, and it also ends when the reason ends.  Each
    // question for the reason doubles the turns to the next one.
    template <WorkSearch Search, StayReason Stay>
    [[nodiscard]] auto stay_before_spin_(Search& search, std::uint64_t sleepy, Stay const& stay) const noexcept {
        auto found = ::foundation::linear::call_lent(search, SearchReach::own);
        detail::StayGap gap = detail::StayGap::first();
        std::uint64_t turns = 0;
        auto has_cause = [this, &search, &stay, &found, &gap, &turns, sleepy]() noexcept {
            if (found.is_some() || events_of_(state_.load_acquire()) != sleepy) return true;
            found = ::foundation::linear::call_lent(search, SearchReach::own);
            if (found.is_some()) return true;
            if (++turns < gap.delay().raw()) return false;
            turns = 0;
            gap = gap.doubled();
            return !::foundation::linear::call_lent(stay);
        };
        auto give_up = []() noexcept { return ::foundation::os::ParkOutcome::gave_up; };
        static_cast<void>(::foundation::os::detail::UnaskedWait::spin_then_park(stay_budget_, has_cause, give_up));
        return found;
    }

    template <class Found>
    [[nodiscard]] Found leave_searching_(Found&& found) noexcept {
        static_cast<void>(state_.fetch_sub_acq_rel(kSearchingOne));
        return static_cast<Found&&>(found);
    }

    // The move of an odd events counter to even of a post and of wake_one, so
    // each sleepy worker fails its CAS of step 4.  A post gives kPostedMark,
    // which the same step sets when a worker sleeps (the end of a search).
    // Gives the state after the move, and writes nothing when nothing changes.
    [[nodiscard]] std::uint64_t move_odd_events_(std::uint64_t mark_beside_a_sleeper = 0) noexcept {
        std::uint64_t state = state_.load_acquire();
        while (true) {
            std::uint64_t const moved = state + ((events_of_(state) & 1) != 0 ? kEventsOne : 0);
            std::uint64_t const next = moved | (sleeping_of_(state) != 0 ? mark_beside_a_sleeper : 0);
            if (next == state || state_.cas_seq_cst(state, next).is_ok()) return next;
            state = state_.load_acquire();
        }
    }

    // Step 2: the events counter that the worker watches, odd.
    [[nodiscard]] std::uint64_t become_sleepy_() noexcept {
        std::uint64_t state = state_.load_acquire();
        while ((events_of_(state) & 1) == 0) {
            if (state_.cas_seq_cst(state, state + kEventsOne).is_ok()) {
                state += kEventsOne;
                break;
            }
            state = state_.load_acquire();
        }
        ::foundation::core::fence_seq_cst();
        return events_of_(state);
    }

    // Step 4: true when the worker moved itself from searching to sleeping,
    // and false when a post moved the counter since step 2.  The same CAS
    // clears the mark posted, because the search of step 3 found no job.
    //
    // A clear in a step after the CAS lets this order of steps lose a job.  Its
    // time window is some nanoseconds, so no test with threads shows it.  The
    // large size of test/model/test_model_sleep_roster.cpp does:
    //   1. Worker A goes to sleep with the CAS, and worker B searches.
    //   2. A post beside the sleeper A counts B as its searcher, wakes nobody,
    //      and sets the mark.
    //   3. A clears the mark.  B finds other work and leaves the search as the
    //      last one.  It sees no mark, so it does not look for the job.
    [[nodiscard]] bool try_mark_sleeping_(RosterWorker worker, std::uint64_t sleepy) noexcept {
        std::uint32_t const index = worker.raw();
        slots_.with_element(slot_of_(index),
                            [](ParkSlot& slot) noexcept { slot.word.store_release(SlotState::sleeping); });
        sleepers_.set(worker);
        std::uint64_t state = state_.load_acquire();
        while (events_of_(state) == sleepy) {
            std::uint64_t const asleep = (state - kSearchingOne + kSleepingOne) & ~kPostedMark;
            if (state_.cas_seq_cst(state, asleep).is_ok()) return true;
            state = state_.load_acquire();
        }
        sleepers_.reset(worker);
        slots_.with_element(slot_of_(index),
                            [](ParkSlot& slot) noexcept { slot.word.store_release(SlotState::awake); });
        return false;
    }

    // Step 5: parks until a waker marks the slot, then searches again.  The
    // proof of the flush of the outbox comes by value from a call in the
    // argument list, so no free runs between the flush and the park.
    void park_(::fixy::futex::FutexKey key, RosterWorker worker,
               ::foundation::alloc::OutboxFlushed /*flushed*/) noexcept {
        slots_.with_element(slot_of_(worker.raw()), [&key](ParkSlot& slot) noexcept {
            while (slot.word.load_acquire() == SlotState::sleeping) {
                static_cast<void>(
                    ::fixy::futex::detail::wait_on(key, slot.word, SlotState::sleeping, ::foundation::core::none)
                        .expect("the kernel refused the futex wait of a worker on its own slot"));
            }
            slot.word.store_release(SlotState::awake);
        });
        sleepers_.reset(worker);
        static_cast<void>(state_.fetch_sub_acq_rel(kSleepingOne - kSearchingOne));
    }

    // Wakes at most count sleepers near the poster, and stops when the sleeper
    // map holds no more.
    void wake_some_(::fixy::futex::FutexKey key, ::foundation::core::Option<RosterWorker> const& poster,
                    std::uint32_t count) noexcept {
        for (std::uint32_t wake = 0; wake < count; ++wake) {
            if (!wake_near_(key, ::foundation::core::Option<RosterWorker>{poster})) return;
        }
    }

    // Wakes one sleeper near the poster: in its group, its node, then the
    // roster (the post).  True when it claimed a sleeper.
    [[nodiscard]] bool wake_near_(::fixy::futex::FutexKey key,
                                  ::foundation::core::Option<RosterWorker> poster) noexcept {
        bool const has_woken_near = std::move(poster).match(
            [this, key](RosterWorker near) noexcept {
                WorkerRanges const ranges = ranges_.at(slot_of_(near.raw()));
                return wake_in_(key, ranges.group_begin, ranges.group_end)
                    || wake_in_(key, ranges.node_begin, ranges.node_end);
            },
            []() noexcept { return false; });
        return has_woken_near || wake_in_(key, 0, workers_);
    }

    // Takes the first sleeper of the workers [begin, end) out of the sleeper
    // map and wakes its slot.  True when it took one.  Complexity: O(w) for
    // the w words of the range.
    [[nodiscard]] bool wake_in_(::fixy::futex::FutexKey key, std::uint32_t begin, std::uint32_t end) noexcept {
        if (begin >= end) return false;
        return sleepers_
            .take_first_in(::foundation::core::Index<MaxWorkers>::check(begin).expect("a worker of the roster"),
                           ::foundation::core::Index<MaxWorkers + 1>::check(end).expect("an end of the workers"))
            .match(
                [this, key](RosterWorker sleeper) noexcept {
                    wake_slot_(key, sleeper.raw());
                    return true;
                },
                []() noexcept { return false; });
    }

    // Marks a claimed slot and wakes its worker when it parks.
    void wake_slot_(::fixy::futex::FutexKey key, std::uint32_t index) noexcept {
        SlotState const before = slots_.with_element(
            slot_of_(index), [](ParkSlot& slot) noexcept { return slot.word.exchange_acq_rel(SlotState::notified); });
        if (before != SlotState::sleeping) return;
        wakes_.add(1);
        static_cast<void>(::fixy::futex::detail::wake_waiters(key, slots_.at(slot_of_(index)).word, 1)
                              .expect("the kernel refused the futex wake of the slot of a worker"));
    }

    alignas(64)::foundation::core::Atomic<std::uint64_t> state_{0};
    // The futex wakes, one shard for each thread (foundation/Sharded.h), so a
    // wake takes no line that another waker writes.
    ::foundation::ShardedTally const wakes_{};
    // The sleeper map: the workers that mark their slots sleeping.
    alignas(64)::foundation::core::AtomicBitSet<MaxWorkers, RosterWorker> sleepers_{};
    alignas(64)::foundation::core::FixedArray<ParkSlot, MaxWorkers> slots_{};
    ::foundation::core::FixedArray<WorkerRanges, MaxWorkers> const ranges_{};
    ::foundation::os::WaitBudget const budget_;
    ::foundation::os::WaitBudget const stay_budget_;
    std::uint32_t const workers_ = 0;
};

}  // namespace fixy::concurrent
