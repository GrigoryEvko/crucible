#pragma once

// A pool of workers that steal work from each other: a join of two halves, a
// loop over the grains of a plan, and a reduce of the grains in a fixed tree.
//
//   run_worker_pool<MaxWorkers>(ctx, options, plan, body)
//                       starts each worker of the plan after the first one
//                       time, runs body(caller) on the calling thread as
//                       worker 0, then stops and joins the workers.  The call
//                       gives the value of the body
//   pool.serve_visitor(ctx, body)
//                       runs body(visitor) on the calling thread, a thread
//                       that is no worker of the pool, as the worker of a
//                       caller slot (the caller slots), and gives its value
//   worker.join(a, b)   runs a and b, each with a worker, returns when both
//                       ended, and gives their values
//   worker.join_waiting_halves(test, reason, a, b)
//                       the same for a test whose halves wait for each other
//   worker.for_each_grain(scope, plan, body)
//                       runs body(worker, grain) one time for each grain of
//                       the plan, with the worker that runs the grain, so a
//                       grain runs its own joins and loops on that worker.  A
//                       grain can fail, and the loop then gives the error of
//                       the lowest failed grain
//   worker.map_grains(alloc, scope, plan, map)
//                       the values of map(worker, grain) in grain order
//   worker.reduce_grains<MaxGrains>(scope, plan, map, combine)
//                       the tree of map(grain) over the grains in grain order
//   worker.for_each_waiting_grain(test, reason, scope, plan, body)
//                       for_each_grain for a test whose grains wait for each
//                       other
//   worker.for_each_waiting_span(test, reason, scope, plan, shape, body)
//                       runs body(worker, span) one time for each span of the
//                       grains of the plan that a member of one call of the
//                       shape takes, for a test that states the shape.  The
//                       shape gives the most ranges and the order of the
//                       members (CallShape of fixy/concurrent/RangeCall.h)
//
// Join
//   Child stealing, as rayon does.  Each worker holds a stack of kDepth frame
//   slots in the pool, one for each depth of its joins.  join(a, b) binds the
//   ErasedJob of the slot of its depth to b (fixy/concurrent/ErasedJob.h),
//   pushes the depth on the ChaseLevDeque of the worker, and posts to the
//   SleepRoster.  It then runs a.  A pop that gives the depth back runs b
//   inline, with no atomic beyond the fence of the pop.  A thief that took b
//   writes its index in the frame, runs the job and opens the PairLatch of
//   the frame.  The joiner then steals from the thief first, so it helps with
//   the work of b, then from each other member, and it waits on the latch,
//   which only the joiner and the thief touch.  No join has a central
//   counter.  A joiner at the depth of the deque runs a and b inline.
//
// Value of a join
//   A join gives nothing when neither half gives a value.  Else it gives a
//   Record of both values, with Unit for a half that gives nothing.  The value
//   of a is a local of the joiner.  The value of b stands in the frame of the
//   join, where the thief writes it before it opens the latch (JoinHalf of
//   fixy/concurrent/ErasedJob.h).  So a count or a sum of a tree of joins needs
//   no Atomic.  A value holds no borrow.
//
// Independent halves
//   One member can run both halves, a first: when no thief takes b, at the
//   depth of the deque, and in a pool of one worker.  Then an a that waits for
//   b never ends.  Some joins at the same time can also hold each member of
//   the pool in such a wait, so a free member at the start proves nothing.
//   So join refuses a half that can write an object that two threads can write,
//   such as an Atomic or a channel (rule 13 of foundation/Closure.h).  The rule
//   refuses it for b too.  A b that waits for a always ends, because the joiner
//   runs a in any case, but no type tells the direction of a wait.  Two bodies
//   that must wait for each other take a thread each (run_joined of
//   fixy/os/ThreadTasks.h).  A test of a steal waits on purpose, so it takes
//   join_waiting_halves, which asks for a context of Test.
//
//   A half can read such an object through const, because then no half writes it.
//   So two halves can walk one graph whose nodes publish a value in an Atomic, and
//   they can share the TaskScope of their caller:
//
//     worker.join([&scope = std::as_const(scope)](Worker& left) { ... },
//                 [&scope = std::as_const(scope)](Worker& right) { ... });
//
//   Such a half asks the scope, and each loop that it runs takes the scope too.  A
//   half that cancels the scope does not compile.  Two parts where an error of one
//   stops the other are two grains of a loop, whose bodies can fail (error of a
//   grain).
//
// Wait of a joiner
//   The joiner helps while the latch is closed, and it spins for kPeerSpin
//   between jobs.  Each job that it runs starts the budget again, so the time
//   of a job never counts in the budget.  When the budget passes with no
//   job, the joiner marks the latch parked and searches and parks through the
//   SleepRoster as each worker does: its search gives the open of the latch
//   first, then a job of the thief, then the work that each member finds, a
//   ticket or a job.  So a post of new work wakes a parked joiner to help, and
//   a joiner never sleeps where no post reaches it.  A thief that opens a latch
//   marked parked wakes the slot of the joiner (wake_one of
//   fixy/concurrent/SleepRoster.h).  The roster holds a slot for each worker
//   and for each caller slot.
//
// Stay of a member
//   A member that ends its part of a call can find each word empty while other
//   members still run a grain.  The caller often makes its next call right after
//   this one, and a grain can take longer than the spin of a member before its
//   park.  A member that sleeps then starts the next call late, the other members
//   take its grains, and the end of that call sends more members to sleep.  So the
//   member stays while the call that it left still runs, for at most PeerSpin, and
//   it takes new work as in its spin (the spin of fixy/concurrent/SleepRoster.h).
//   Its spin starts again when the call ends.  A call with long grains thus costs
//   each member at most this one time.
//
//   A member that stays holds a CPU.  So no member stays when two members can share
//   a CPU, or when a CPU limit holds the process: there the member that still runs
//   a grain can need it (MemberCpus, stay_budget_of).  Only the loop of a worker
//   stays.  A joiner and a caller wait hot for their own end already.
//
// Life of a published job
//   A join returns only when b ended, on each path: a pop of its own depth
//   runs b inline, and a lost pop waits until the thief opened the latch,
//   also when a cancel of a scope ended a and when the thief starts b late.
//   So the body of b lives in the frame of the join until the thief ended it,
//   and the job of b never leaves its slot.  The joiner rearms the latch
//   after its wait, so a slot takes its next job only after the open of its
//   last one.
//
// Grains
//   Each loop of the grains runs one call of ranges
//   (fixy/concurrent/RangeCall.h).  The call cuts its grains into one
//   contiguous range for each member that can take one, at most one for each
//   grain, by shard_start of foundation/core/Arithmetic.h.  The caller runs
//   range 0.  The pool posts the ticket of each other range to the mailbox
//   of the worker that the map of the caller names, and wakes that worker
//   (wake_one of fixy/concurrent/SleepRoster.h).  The map of a worker is its
//   steal order, and the map of a caller slot is the workers from the first
//   worker of the slot (first_worker_of_slot of fixy/concurrent/WorkerPlan.h).
//   A call whose shape has MemberOrder::spread takes the workers in the
//   order that spreads it over the dies of the host in place of the near one
//   (fixy/concurrent/SpreadOrder.h).  A caller slot counts there as the member
//   at the place of its first worker, because the pool does not know its CPU,
//   and the map names that worker last.  So two calls of one caller with one
//   count of grains and one order give each grain to the same worker first, and
//   the calls of some callers with few ranges name different workers.  A
//   mailbox that holds the ticket of another call sends the new ticket to the
//   next workers of the map.  The owner of a range takes grains from its front,
//   and a member that ended its own range takes whole grains from the back of
//   each other range, so no range blocks the call: a worker that is busy and
//   never takes its ticket leaves its range to the others, and the caller takes
//   its ticket back.  The slot of a call is a part of the pool, one for each
//   member and each depth, and the call returns only when each grain ended and
//   each ticket settled.  A call of one range, and a call of a worker at the
//   depth of its deque, runs the grains inline in order.
//
// Independent grains
//   One member can run each grain of a call, in order.  So a grain that waits for a
//   later one never ends, as a half of a join.  Each loop of the grains thus
//   refuses a body that can write an object that two threads can write (rule 13 of
//   foundation/Closure.h).  A grain gives its result as its value, through
//   map_grains or reduce_grains.  A grain that only adds to a count that no sibling
//   can wait on takes a ShardedTally of foundation/Sharded.h.  A test whose grains
//   wait on purpose takes for_each_waiting_grain, which asks for a context of Test.
//
// Error of a grain
//   A body of a grain can give a Result.  No member that sees an error starts a grain
//   with a higher number, and each lower grain still runs.  So the loop gives the error
//   of the lowest failed grain, which does not depend on the schedule
//   (fixy/concurrent/GrainResults.h).  No grain reads that another one failed.  A
//   loop whose body gives no Result has no word of the errors.
//
//   The error stops one loop.  A body that runs a loop of its own gives the error of
//   that loop as its value, so the error goes up through each loop.  A thread that
//   must stop all loops of a scope cancels the scope, outside of its grains.
//
// Tickets of others
//   A ticket names its call and its range, and not the member that runs it.
//   So each member can take the ticket of the mailbox of another worker.  It
//   reads the mailboxes of others only in a search of the wide reach (the
//   reach of fixy/concurrent/SleepRoster.h), after its own mailbox and the
//   deques.  Each such read copies a line that the named worker spins on.
//
//   A named worker that does not sleep can come back to its mailbox at once,
//   or it can be busy for a long time.  Its mark tells the two apart: the loop
//   of a worker sets the mark before it runs what it found, and clears it at
//   the end.  When some member sleeps, the call wakes one sleeper for each
//   ticket that lies in the mailbox of a marked worker.  A worker that sets its
//   mark runs a seq_cst fence and reads its mailbox one more time.  The caller
//   posts the ticket, runs its fence and reads the mark.  So the caller sees
//   the mark, or the worker sees the ticket and wakes a sleeper for it.  A
//   worker with a clear mark comes to its ticket by itself.  So a call in a
//   short loop makes no system call for a worker that just ended its last
//   ticket, and each grain stays with the worker whose cache holds its data.
//
//   The worker that wakes a sleeper must also see one in the sleeper map.  The
//   caller learns after its fence that a member sleeps, from the state of the
//   roster.  So it runs a second seq_cst fence before it reads the marks.  When
//   it then reads an old mark, its second fence comes before the fence of the
//   worker, and the worker sees each sleeper that the caller counted.  With no
//   second fence, the rules of C++ let the worker read an old sleeper map, and
//   the ticket waits beside a sleeper.  By the memory models of x86-64 and of
//   aarch64 the order cannot occur there: the caller reads the state of the
//   roster with acquire order, so the read of the mark comes after it, and a
//   store becomes visible to each other core at one time.  The fence makes the
//   order a rule of the code and not of the processor.
//
//   One taker gets a ticket.  A worker takes the ticket of a mailbox with an
//   exchange of its word to empty, and the caller takes its ticket back with a
//   compare-and-swap from the ticket to empty.  The first of these steps gets
//   the ticket, and each later step finds another word.  The ticket is one
//   part of the pending count of its call until its taker settles it, after
//   the last read of the call by the taker.  So the slot of a call neither
//   ends nor takes the next job while a ticket is in a mailbox or in the
//   hands of a member.
//
//   No wake is lost.  The caller puts its tickets in the mailboxes, and then
//   announce_jobs runs a seq_cst fence and moves an odd events counter to
//   even.  A member makes the counter odd and runs its fence before its last
//   search, which reads each mailbox.  So the last search finds the ticket,
//   or the move of the counter refuses the sleep of the member, whose next
//   search is wide again.  A member that slept before the announce is a
//   sleeper in the count that the announce reads, so the caller goes on to
//   the marks.
//
//   A woken member can find another ticket than the one that it woke for.  So
//   a member whose wide search found an end looks at the mailboxes one more
//   time, and it wakes one more sleeper when a ticket is left.  It saw the
//   wake, so it sees each ticket that its waker saw.  Thus no ticket waits
//   while a member sleeps, and no waker counts on a member that searches,
//   which can find other work first.  When each member is busy, the call ends
//   also with no taker, because each member of the call takes grains from the
//   back of that range, and the caller takes the ticket back.
//
//   A ticket runs its range by the takes of the range, whoever took it.  So a
//   taker changes which worker runs a grain, and no bit of a result.
//
// Mode of a job
//   A half and a grain run in the floating-point control of the thread that
//   gave them away (the jobs of other threads of foundation/os/FpControl.h).
//   A join puts the control of its thread in the frame of its b, and a call
//   puts the control of its caller in its slot.  A member that takes the job
//   compares its own register one time, and it runs the job in a frame of the
//   control when the two differ.  So a result depends neither on the member
//   that runs the job nor on the mode in which a worker started.  A body that
//   wants a mode of its own opens a scope inside, and each job that it gives
//   away in the scope carries the mode of the scope.
//
// Determinism
//   reduce_grains writes map(grain) in the slot of the grain, and the caller
//   combines the slots with reduce_by_tree of foundation/core/Reduce.h.  The
//   bounds of a grain come only from the plan, a slot only from its grain,
//   and the tree only from the slot order.  Each grain runs in the mode of the
//   caller (the mode of a job).  So a take of another member changes which
//   worker computes a slot, and no bit of the result.  The slots are a
//   FixedArray of MaxGrains values in the frame of the call, so a reduce
//   allocates nothing.
//
// Scope
//   A TaskScope holds one cancel word on its own cache line.  A grain reads
//   it at its start, so a cancel stops each grain that did not start, and the
//   loop gives the error Cancelled.  Cancelled wins over the error of a grain.  A
//   grain cannot cancel the scope of its loop, because a sibling could wait for
//   that (the independent grains).  The caller of the run, a second thread or a
//   timer cancels it.
//
// Workers
//   The pool holds one deque for each worker, and its constructor mints the
//   stealer end of each one (mint_chase_lev_stealer), so each thief can steal
//   from the start.  A worker mints the owner end of its own deque on its own
//   thread.  A worker with no work takes the ticket of its mailbox first,
//   then searches by the plan, then looks for a ticket of another worker (the
//   tickets of others).  When it finds nothing, it spins for about the time of
//   one wake and then parks, both through the SleepRoster.  So the calls that
//   follow each other within that time find the workers awake.  The caller is
//   worker 0 of its own call.  The pool lives in the frame of
//   run_worker_pool, which joins each worker before it returns.
//
// Plan
//   The pool holds the WorkerPlan of its workers by value
//   (fixy/concurrent/WorkerPlan.h): the place of each worker, which the
//   SleepRoster reads, and the steal order.  A search of a worker walks the
//   other workers by the rings of its steal order, near first, two rounds of
//   each ring, and then the claimed caller slots in slot order.  A lost race
//   tries the same victim one more time.  A caller slot has no place in the
//   plan, so its search walks each worker one time from worker 0, and then
//   the other claimed slots.  A plan of the host also gives each worker a
//   CPU, which the seats of PoolHost take.  run_worker_pool starts its
//   workers in one call of the thread door, so they take the options of the
//   call.
//
// Caller slots
//   A pool of MaxCallers caller slots also serves threads that are no worker
//   of it, such as the callers of PoolHost of fixy/concurrent/PoolHost.h.  A
//   caller claims a free slot and becomes the worker of the slot on its own
//   thread for the call: it mints the owner end of the deque of the slot,
//   runs its body, and joins, publishes and helps as each worker does.  The
//   workers steal from the deque of each claimed slot.  The end of the call
//   releases the owner end, which gives the claim of the deque back
//   (fixy/concurrent/ChaseLevDeque.h), and frees the slot for the next
//   caller.  So the body starts at once on the calling thread, with no
//   handoff and no wake before its first grain.  A caller that waits on a
//   stolen half steals in the meantime, so a call from inside a body that a
//   worker runs cannot leave each worker parked on a job that no free worker
//   takes.  A pool that hands each call to a queue of its workers and parks
//   the caller has that deadlock, unless it knows its own threads through
//   state of the thread, which the base refuses.
//
//   The claimed slots are the keys of an AtomicBitSet of
//   foundation/core/AtomicBitSet.h.  A claim takes the first free slot with
//   a compare-and-swap of its word, and a worker of a search reads a snapshot
//   of the set one time and steals only from the claimed slots.
//
//   A caller that finds each slot claimed runs its body alone on its own
//   thread: its worker has a private deque that no thief reads, and it
//   starts at the depth of the deque, so each join and each split runs
//   inline.  The run has no wait, and a reduce gives the same bits, because
//   the bits come only from the plan.  Only its parallelism goes.  A caller
//   that waited for a free slot could deadlock: a worker that runs a stolen
//   half of a call can take a grain whose body makes a call, and while it
//   waits with no help, the holders of the slots wait on its latches.
//
// Doors of the pool
//   Each door of the pool that a worker calls is const, and it writes only
//   parts that two threads can write: atomics, the deques, the latches and the
//   slots of the jobs, whose protocol gives each job to one thread at a time
//   through the keys of a frame.  So the pool states synchronized{}
//   (foundation/Transfer.h).  The constructor takes a PoolKey, which only
//   PoolHost and run_worker_pool build, so no other code holds a pool.  The
//   doors of a join take the worker of the caller, which only the pool
//   builds, and they read its index from it, so no caller names the frame of
//   another worker.
//
// Gate
//   The pool starts threads, parks and wakes them, and reads the counter of
//   the core in its spins, so run_worker_pool takes a context that starts
//   threads, may use the futex and owns Nondet.  The pool keeps the key of
//   the futex call and the bare tag of Nondet that the context gave, as
//   ParkWord keeps the key.  A visitor parks on its slot of the roster while
//   it waits for a join, so serve_visitor takes a context that owns Block.
//   The park calls the futex with the key of the pool.
//
//   A visitor owns no Nondet.  The steals race, and the spins and the
//   snapshots of the deques read the counter of the core, but no result of a
//   call depends on them: a join gives the values of its halves in the order
//   of the call, each grain runs one time and writes only its own slot, and a
//   reduce combines the slots by the fixed tree of reduce_by_tree, whose shape
//   comes only from the plan.  So the pool keeps the race inside itself, under
//   the tag of Nondet of its mint, and a caller of a loop carries no Nondet
//   for it.  Only a door whose
//   value depends on the schedule takes Nondet from its caller, such as
//   count_steals.  A body of a join, of a grain and of a map runs on other
//   threads while its caller waits inside the call, so it passes a closure
//   check of foundation/Closure.h: each borrow is Synchronized, or const and
//   Shareable, such as a View of the inputs of a loop.  A half of a join
//   passes join_half_policy of fixy/concurrent/ErasedJob.h: the door checks
//   each half alone, so each value that it owns is SendableBeside, and the
//   other half cannot write what it reads through it.  The door also refuses a
//   half that can wait for the other one (the independent halves), and a half
//   that can end a channel that the other half names
//   (EndNoChannelOfAnother of foundation/core/ChannelOwner.h).  The workers call
//   the one object of a body of a grain and of a map at the same time, many
//   times each, so such a body passes pool_grain_policy, and each value that
//   it owns is Shareable too.  The policy also refuses a body that can wait for
//   another grain (the independent grains).  The frame of a half, of a grain
//   and of a map ends inside the call, so each policy also refuses a body that
//   can keep a borrow of that frame in an object of its caller (rule 11 of the
//   check).
//
//   A half and a grain write no Atomic of their caller, so the order of the
//   members gives no value to a program.  The claim holds for the doors of the
//   pool and not for a thread outside of the call: a body can read an Atomic
//   through const while such a thread writes it.  The two doors for a test
//   admit each race.

#include <fixy/Mutation.h>
#include <fixy/concurrent/ChaseLevDeque.h>
#include <fixy/concurrent/ErasedJob.h>
#include <fixy/concurrent/EventCount.h>
#include <fixy/concurrent/GrainResults.h>
#include <fixy/concurrent/PairLatch.h>
#include <fixy/concurrent/RangeCall.h>
#include <fixy/concurrent/SleepRoster.h>
#include <fixy/concurrent/WorkerPlan.h>
#include <fixy/os/Futex.h>
#include <fixy/os/SpinBudget.h>
#include <fixy/os/ThreadTasks.h>
#include <foundation/Closure.h>
#include <foundation/Linear.h>
#include <foundation/ByteSeal.h>
#include <foundation/NoObject.h>
#include <foundation/Pinned.h>
#include <foundation/Platform.h>
#include <foundation/Sharded.h>
#include <foundation/SoleWriterProof.h>
#include <foundation/Transfer.h>
#include <foundation/algebra/lattices/AffinityLattice.h>
#include <foundation/alloc/Outbox.h>
#include <foundation/core/Array.h>
#include <foundation/core/Atomic.h>
#include <foundation/core/AtomicBitSet.h>
#include <foundation/core/BitSet.h>
#include <foundation/core/ChannelOwner.h>
#include <foundation/core/Choice.h>
#include <foundation/core/Compare.h>
#include <foundation/core/Fatal.h>
#include <foundation/core/Index.h>
#include <foundation/core/List.h>
#include <foundation/core/Reduce.h>
#include <foundation/core/Ref.h>
#include <foundation/core/Region.h>
#include <foundation/core/SharedRow.h>
#include <foundation/core/TypeParts.h>
#include <foundation/effects/Ctx.h>
#include <foundation/effects/Effect.h>
#include <foundation/os/FpControl.h>
#include <foundation/os/SpinHint.h>
#include <foundation/os/WaitBudget.h>
#include <foundation/reflect/Instance.h>

#include <concepts>
#include <cstddef>
#include <cstdint>
#include <type_traits>
#include <utility>

namespace fixy::spawn {

// The runner of the parallel loops, which fixy/concurrent/Spawn.h defines.
class ParallelForRunner;

}  // namespace fixy::spawn

namespace fixy::concurrent {

// The scope of the work of a loop: one cancel mark on its own cache line.  Only a holder
// of a scope that is not const can cancel it.  The holder of a const scope asks it, as each
// loop does, so two halves of a join can share it (the independent halves).
class alignas(64) TaskScope : ::foundation::Pinned<TaskScope> {
public:
    constexpr TaskScope() noexcept = default;

    // Stops each grain that did not start.  Any thread can cancel, and a
    // second cancel changes nothing.
    void cancel() noexcept { static_cast<void>(cancel_mark_.try_advance(1)); }

    // True when a thread cancelled the scope.  A cancel from another thread
    // can land at each instruction, so the read takes the bare tag of Nondet.
    [[nodiscard]] bool is_cancelled(::foundation::effects::cap::Nondet /*nondet*/) const noexcept {
        return cancel_mark_.get() != 0;
    }

private:
    // 0 until the first cancel, then 1 for good: the mark only moves
    // forward, so no write ends a cancel.
    ::fixy::AtomicMonotonic<std::uint64_t> cancel_mark_ = ::fixy::mint_atomic_monotonic<std::uint64_t>(0);
};

// The roles of the three proofs of a frame (the frame).
struct FramePublisher final {};
struct FrameThief final {};
struct FrameWaiter final {};

template <std::size_t MaxWorkers, std::size_t MaxCallers>
class WorkerPool;

// The frame of one depth of one worker (the join).  The joiner publishes the
// job of its b, a thief runs it and opens the latch, and the joiner waits for
// the open (the wait of a joiner) and rearms the latch.  The job is a plain
// part, so each door that writes it takes a key: the key of the publisher,
// which only the proof of the one owner of the deque of the frame opens, and
// the key of the thief, which only the proof of the winner of the steal of
// the depth of the frame opens.  The doors of the wait take the key of the
// waiter, which only the proof of the joiner opens, so no other thread marks
// the latch parked or rearms it.  Owner mints the proofs, and only Owner
// builds a key from a proof, so its protocol keeps one holder of each at a
// time (the doors of a synchronized class of foundation/Transfer.h).  Arg is
// the worker that a job takes.
template <class Arg, class Owner>
class[[= ::foundation::transfer::synchronized{}]] JobFrame : ::foundation::Pinned<JobFrame<Arg, Owner>> {
public:
    // The key of the publisher, for one call of the joiner.
    class[[= ::foundation::linear::authority{}]][[= ::foundation::transfer::not_shareable{}]] PublishKey final {
        [[no_unique_address]] ::foundation::lifetime::byte_seal seal_{};

        friend Owner;
        explicit constexpr PublishKey(::foundation::SoleWriterProof<Owner, FramePublisher> const& /*proof*/) noexcept {}

    public:
        PublishKey(PublishKey const&) = delete("a key of the publisher lives for one call of its frame");
        PublishKey& operator=(PublishKey const&) = delete("a key of the publisher lives for one call of its frame");
        ~PublishKey() = default;
    };

    // The key of the thief, for one call of the thief.
    class[[= ::foundation::linear::authority{}]][[= ::foundation::transfer::not_shareable{}]] ThiefKey final {
        [[no_unique_address]] ::foundation::lifetime::byte_seal seal_{};

        friend Owner;
        explicit constexpr ThiefKey(::foundation::SoleWriterProof<Owner, FrameThief> const& /*proof*/) noexcept {}

    public:
        ThiefKey(ThiefKey const&) = delete("a key of the thief lives for one call of its frame");
        ThiefKey& operator=(ThiefKey const&) = delete("a key of the thief lives for one call of its frame");
        ~ThiefKey() = default;
    };

    // The key of the waiter, for one wait of the joiner.
    class[[= ::foundation::linear::authority{}]][[= ::foundation::transfer::not_shareable{}]] WaitKey final {
        [[no_unique_address]] ::foundation::lifetime::byte_seal seal_{};

        friend Owner;
        explicit constexpr WaitKey(::foundation::SoleWriterProof<Owner, FrameWaiter> const& /*proof*/) noexcept {}

    public:
        WaitKey(WaitKey const&) = delete("a key of the waiter lives for one wait of its frame");
        WaitKey& operator=(WaitKey const&) = delete("a key of the waiter lives for one wait of its frame");
        ~WaitKey() = default;
    };

    constexpr JobFrame() noexcept = default;

    // The joiner: binds the job of the frame to its half b, before the push of
    // its depth, with the control of the register of the joiner (the mode of a
    // job).  The job lives in its slot (fixy/concurrent/ErasedJob.h).  Each class
    // makes a proof of its own, so the key of an Owner tells nothing of the life
    // of the half.  Thus only a frame of a pool publishes, and its join keeps the
    // half until the run ended.
    template <class Body>
        requires HalfJobBody<Body, Arg>
    void publish(PublishKey const& /*key*/, JoinHalf<Body, Arg>& half,
                 ::foundation::os::FpControlWord const& control) noexcept {
        static_assert(::foundation::reflect::IsInstanceOf<Owner, ^^WorkerPool>,
                      "JobFrame::publish: only a WorkerPool binds the job of a frame, to a half of its join");
        thief_.store_release(kNoThief);
        job_.bind_(half);
        control_ = control;
    }

    // The thief: the control that the job runs in, before the run of the job.
    [[nodiscard]] ::foundation::os::FpControlWord control(ThiefKey const& /*key*/) const noexcept { return control_; }

    // The thief: runs the job, then opens the latch, and gives true when the
    // joiner marked the latch parked, so the thief wakes the joiner where it
    // parks.  The joiner can publish its next job after the open, so the thief
    // reads nothing of the frame after it.
    [[nodiscard]] bool run_stolen(ThiefKey const& /*key*/, Arg& thief, std::uint32_t index) noexcept {
        thief_.store_release(index);
        job_.run(thief);
        return done_.open_and_test_parked();
    }

    // The index of the thief that runs the job, or no value before a thief
    // took it.
    [[nodiscard]] ::foundation::core::Option<std::uint32_t> thief() const noexcept {
        std::uint32_t const index = thief_.load_acquire();
        if (index == kNoThief) return ::foundation::core::none;
        return ::foundation::core::Option<std::uint32_t>::some(index);
    }

    // The joiner: true when the thief opened the latch, with acquire order.
    [[nodiscard]] bool is_open(WaitKey const& /*key*/) const noexcept { return done_.is_open(); }

    // The joiner, before it parks in the roster of the pool: marks the latch
    // parked, and gives false when the latch is open (the park elsewhere of
    // fixy/concurrent/PairLatch.h).
    [[nodiscard]] bool try_mark_parked(WaitKey const& /*key*/) const noexcept { return done_.try_mark_parked(); }

    // The joiner, after the open: closes the latch for the next job of the
    // frame (the life of a published job).
    void rearm(WaitKey const& /*key*/) const noexcept { done_.rearm(); }

private:
    // The word of the thief before a thief took the job: no index of a
    // member, which the pool holds below 1023.
    static constexpr std::uint32_t kNoThief = ~std::uint32_t{0};

    JobSlot<Arg> job_{};
    ::foundation::os::FpControlWord control_ = ::foundation::os::FpControlWord::at_process_start();
    mutable ::foundation::core::Atomic<std::uint32_t> thief_{kNoThief};
    // The bytes before the latch, which starts a cache line of its own, so
    // the frame holds no padding byte.
    ::foundation::core::FixedArray<std::uint8_t, 64 - sizeof(JobSlot<Arg>) - sizeof(::foundation::os::FpControlWord)
                                                     - sizeof(::foundation::core::Atomic<std::uint32_t>)> const pad_{};
    mutable PairLatch done_{};
};

template <std::size_t MaxWorkers, std::size_t MaxCallers>
class PoolHost;

namespace detail {
struct ScopedPoolRun;
}  // namespace detail

// The key of the constructor of a pool (the doors of the pool): only the two
// owners of a pool build one, PoolHost of fixy/concurrent/PoolHost.h and the
// scoped run of run_worker_pool.  So no other code holds a pool, and each
// door of the pool that takes a worker takes one that the pool built.
template <std::size_t MaxWorkers, std::size_t MaxCallers>
class PoolKey final {
    friend class PoolHost<MaxWorkers, MaxCallers>;
    friend struct detail::ScopedPoolRun;
    constexpr PoolKey() noexcept = default;

    [[no_unique_address]] ::foundation::lifetime::byte_seal seal_{};
};

// Whether each member of a pool has a CPU of its own (the stay of a member, the look at the
// left tickets in wake_for_a_left_ticket_, and the spin before a park in park_budget_of_).
enum class MemberCpus : std::uint8_t {
    shared = 0,
    one_each = 1,
};

namespace detail {

// The CPUs of the members of a pool, one of them the calling thread.  given holds the CPUs
// of the members that the pool starts, or none when they take the ones of the starter.
// Complexity: one system call.
[[nodiscard]] MemberCpus member_cpus_of(::foundation::algebra::lattices::AffinityMask const& given,
                                        std::size_t members) noexcept;

// The budget of a stay of a member (the stay of a member): the time most.  It is zero when
// a member that stays can hold the CPU that another member needs: some members share a
// CPU, or a CPU limit holds the process.
[[nodiscard]] ::foundation::os::WaitBudget stay_budget_of(::foundation::effects::cap::Nondet nondet, MemberCpus cpus,
                                                          SpinTime most) noexcept;

}  // namespace detail

// A context that runs a pool: it starts threads, may use the futex, owns
// Nondet for the spins, and owns Alloc for the frames of the threads.
template <class Ctx>
concept CtxRunsWorkerPool = ::fixy::thread::CtxStartsThreads<Ctx> && ::fixy::futex::CtxMayUseFutex<Ctx>
                         && ::foundation::effects::CtxOwnsAllOf<Ctx, ::foundation::effects::Effect::Nondet,
                                                                ::foundation::effects::Effect::Alloc>;

// A context of a visitor of a pool (the caller slots): it owns Block, because
// it parks on the latches of its joins.  The park calls the futex with the
// key of the pool, which the context of the mint of the pool granted, so the
// visitor needs no grant of the futex call.  It owns no Nondet: the pool keeps
// its race inside itself (the gate).
template <class Ctx>
concept CtxVisitsPool = ::foundation::effects::IsCtx<Ctx>
                     && ::foundation::effects::CtxOwnsCapability<Ctx, ::foundation::effects::Effect::Block>;

// The halves of one call of a join (the join): two objects that the caller
// moves in, and each of them a JoinBody of fixy/concurrent/ErasedJob.h.
template <class Worker, class A, class B>
concept JoinHalves = !::fixy::thread::NamesABodyAsAnLvalue<A, B> && JoinBody<A, Worker> && JoinBody<B, Worker>
                  && !std::is_const_v<std::remove_reference_t<B>>;

// The value of a join (the value of a join): nothing when no half gives a value,
// else a Record of the value of a and the value of b.
template <class Worker, class A, class B>
using join_value_t =
    std::conditional_t<std::is_void_v<::foundation::linear::lent_result_t<A&, Worker&>>
                           && std::is_void_v<::foundation::linear::lent_result_t<B&, Worker&>>,
                       void, ::foundation::core::Record<half_value_t<A, Worker>, half_value_t<B, Worker>>>;

// A body of a run of a pool: it takes the worker that runs it, and its value
// is a FrameResult of foundation/core/Choice.h, no value or a value that
// holds no borrow.  The run gives Unit for no value.  The worker is a local of
// the run, so a Ref of it in the value would dangle after the run.
template <class Body, class Worker>
concept PoolRunBody = ::foundation::linear::LentNothrowCall<Body&, Worker&>
                   && ::foundation::core::FrameResult<::foundation::linear::lent_result_t<Body&, Worker&>,
                                                      ::foundation::brand::DefaultBrand>;

// What a body of a grain gives, for the worker that runs the grain and the GrainId of
// the grain (foundation/core/Reduce.h).
template <class Body, class Worker>
using grain_given_t = ::foundation::linear::lent_result_t<Body const&, Worker&, ::foundation::core::GrainId>;

// A body of for_each_grain: it takes the worker that runs the grain and the GrainId of
// the grain, and it gives nothing, or a Result of Unit with a GrainErrorValue
// (fixy/concurrent/GrainResults.h).  A grain that has parallel work of its own runs it
// through that worker, with its join and its loops, and claims no caller slot.  A grain
// that gives a value is a map of map_grains.
template <class Body, class Worker>
concept GrainBody = ::foundation::linear::LentNothrowCall<Body const&, Worker&, ::foundation::core::GrainId>
                 && GrainGiven<grain_given_t<Body, Worker>>
                 && (std::is_void_v<grain_given_t<Body, Worker>>
                     || (GivesGrainError<grain_given_t<Body, Worker>>
                         && std::same_as<grain_value_t<grain_given_t<Body, Worker>>, ::foundation::core::Unit>));

// A map of map_grains: a body of a grain that gives a value, or a Result of a value with
// a GrainErrorValue.  The value is an object and no reference.  It crosses to the thread of
// the caller and holds no borrow of the frame of the grain, as the value of a half of a
// join (JoinedValue of fixy/os/ThreadTasks.h).
template <class Map, class Worker>
concept GrainMap = ::foundation::linear::LentNothrowCall<Map const&, Worker&, ::foundation::core::GrainId>
                && std::is_object_v<grain_given_t<Map, Worker>> && GrainGiven<grain_given_t<Map, Worker>>
                && ::fixy::thread::detail::JoinedValue<grain_value_t<grain_given_t<Map, Worker>>>;

// A body of a span: it takes the worker that runs the span and the GrainSpan
// of fixy/concurrent/RangeCall.h, and it gives no value.
template <class Body, class Worker>
concept SpanBody = ::foundation::linear::LentNothrowCall<Body const&, Worker&, GrainSpan>
                && std::is_void_v<::foundation::linear::lent_result_t<Body const&, Worker&, GrainSpan>>;

// The shape of a call that asks for one range for each member that can take one,
// the near members first.
inline constexpr CallShape kEachMember{.most_ranges = RangeCount{0xFFFFFFFF}, .order = MemberOrder::near};

// A value of a grain of a reduce: a trivially copyable value of 4 or 8 bytes,
// whose bits cross threads in an Atomic of the base.
template <class Value>
concept GrainValue = std::is_trivially_copyable_v<Value> && (sizeof(Value) == 4 || sizeof(Value) == 8);

// The word of the bits of a value of a grain.
template <GrainValue Value>
using GrainWord = std::conditional_t<sizeof(Value) == 4, std::uint32_t, std::uint64_t>;

// What a map of reduce_grains gives for a grain.
template <class Map>
using reduce_given_t = ::foundation::linear::lent_result_t<Map const&, ::foundation::core::GrainId>;

// A map of reduce_grains: it takes the GrainId of the grain, and it gives a GrainValue, or
// a Result of one with a GrainErrorValue.  The value crosses to the thread of the caller,
// so it passes the test of the value of a half (JoinedValue of fixy/os/ThreadTasks.h).
template <class Map>
concept ReduceMap = ::foundation::linear::LentNothrowCall<Map const&, ::foundation::core::GrainId>
                 && !std::is_void_v<reduce_given_t<Map>> && GrainGiven<reduce_given_t<Map>>
                 && GrainValue<grain_value_t<reduce_given_t<Map>>>
                 && ::fixy::thread::detail::JoinedValue<grain_value_t<reduce_given_t<Map>>>;

// The worker of one thread of a pool (the workers).  A body of a join or of a
// pool takes it by reference.  It names the deque of its thread, so it does
// not copy or move.  Each door returns only after the last member ended the
// bodies that it lent, so the class states keeps_own_borrows{} of
// foundation/core/TypeParts.h.  A body of a frame door, such as with_mut of an
// array, can thus run a join or a loop over the parts of its frame.  A joiner
// can sleep, and it can help with a job of another caller.  So the class also
// states parks_its_caller{} of foundation/Transfer.h, and no body under a lock and
// no kernel reaches a worker.
template <std::size_t MaxWorkers, std::size_t MaxCallers>
class[[= ::foundation::core::keeps_own_borrows{}]][[= ::foundation::transfer::parks_its_caller{}]] PoolWorker {
public:
    using Pool = WorkerPool<MaxWorkers, MaxCallers>;

    PoolWorker(PoolWorker const&) = delete("a worker names the deque of its thread");
    PoolWorker& operator=(PoolWorker const&) = delete("a worker names the deque of its thread");

    // The index of the member that runs this worker: a seat, a caller slot,
    // or a worker that runs alone.  The steals pick the member that runs a
    // half or a grain, so the read takes the bare tag of Nondet.
    [[nodiscard]] std::uint32_t index(::foundation::effects::cap::Nondet /*nondet*/) const noexcept { return index_; }

    // Runs a and b, each with a worker, returns when both ended, and gives
    // their values (the join, the value of a join, the life of a published
    // job).  A half that can wait for the other one is refused (the
    // independent halves).  The halves come by move into the frame of the
    // call, so they are two objects, and no two threads call one object (the
    // bodies by move of fixy/os/ThreadTasks.h).  Complexity: O(1) for a b that
    // no thief takes.
    template <class A, class B>
        requires JoinHalves<PoolWorker, A, B>
    [[nodiscard]] join_value_t<PoolWorker, A, B> join(A&& a, B&& b) noexcept {
        return join_as_<join_half_policy>(static_cast<A&&>(a), static_cast<B&&>(b));
    }

    // join for a test whose halves wait for each other on purpose, with the
    // reason of the test (the independent halves).  Such a call ends only when
    // another member takes b, so the test keeps a member free.
    template <class TestCtx, class A, class B>
        requires ::fixy::thread::CtxRunsRawProbes<TestCtx> && JoinHalves<PoolWorker, A, B>
    [[nodiscard]] join_value_t<PoolWorker, A, B>
    join_waiting_halves(TestCtx const& /*test*/, ::fixy::thread::RawProbeReason /*reason*/, A&& a, B&& b) noexcept {
        return join_as_<half_job_policy>(static_cast<A&&>(a), static_cast<B&&>(b));
    }

    // A half that the caller names as an lvalue stays an object of the
    // caller, so one object given two times would run on two threads.
    template <class A, class B>
        requires ::fixy::thread::NamesABodyAsAnLvalue<A, B>
    void join(A&& a, B&& b) = delete("join takes each half by move, so that two halves are two objects: write the "
                                     "lambda in the call, or pass std::move(half)");

    // Runs body(worker, grain) one time for each grain of the plan that
    // starts before a cancel of the scope, with the worker that runs the grain
    // (the grains, the scope).  A body that gives a Result stops the grains
    // above it with its error, and the loop gives the error of the lowest failed
    // grain (fixy/concurrent/GrainResults.h).  A body that can wait for another
    // grain is refused (the independent grains).
    template <std::size_t Grain, GrainBody<PoolWorker> Body>
    [[nodiscard]] loop_result_t<::foundation::core::Unit, grain_given_t<Body, PoolWorker>>
    for_each_grain(TaskScope const& scope, ::foundation::core::GrainPlan<Grain> plan, Body const& body) noexcept {
        ::foundation::linear::lend_kept(body);
        constexpr ::foundation::closure::ClosureVerdict verdict = grain_verdict_<GrainDoor::ForEachGrain, Body>();
        static_assert(verdict.is_admitted(), verdict);
        return run_grains_(scope, plan.grain_count(), body);
    }

    // for_each_grain for a test whose grains wait for each other or write an
    // Atomic of the test, with the reason of the test (the independent grains).
    // A call whose grains wait ends only when enough members take part, so the
    // test keeps them free.
    template <class TestCtx, std::size_t Grain, GrainBody<PoolWorker> Body>
        requires ::fixy::thread::CtxRunsRawProbes<TestCtx>
    [[nodiscard]] loop_result_t<::foundation::core::Unit, grain_given_t<Body, PoolWorker>>
    for_each_waiting_grain(TestCtx const& /*test*/, ::fixy::thread::RawProbeReason /*reason*/, TaskScope const& scope,
                           ::foundation::core::GrainPlan<Grain> plan, Body const& body) noexcept {
        ::foundation::linear::lend_kept(body);
        constexpr ::foundation::closure::ClosureVerdict verdict =
            grain_verdict_<GrainDoor::ForEachWaitingGrain, Body>();
        static_assert(verdict.is_admitted(), verdict);
        return run_grains_(scope, plan.grain_count(), body);
    }

    // The values of map(worker, grain) for each grain of the plan, in grain
    // order, in storage of the heap.  The loop gives the values only when each
    // grain ended well (fixy/concurrent/GrainResults.h).  A map that can wait for
    // another grain is refused (the independent grains).  Complexity: one move of
    // each value from its place into the array.
    template <std::size_t Grain, GrainMap<PoolWorker> Map>
    [[nodiscard]] auto map_grains(::foundation::effects::cap::Alloc alloc, TaskScope const& scope,
                                  ::foundation::core::GrainPlan<Grain> plan, Map const& map) noexcept {
        namespace core = ::foundation::core;
        using Given = grain_given_t<Map, PoolWorker>;
        using Value = grain_value_t<Given>;
        using Place = core::Option<Value>;
        using Values = core::HeapArray<Value>;
        using Answer = loop_result_t<Values, Given>;
        ::foundation::linear::lend_kept(map);
        constexpr ::foundation::closure::ClosureVerdict verdict = grain_verdict_<GrainDoor::MapGrains, Map>();
        static_assert(verdict.is_admitted(), verdict);
        std::size_t const grains = plan.grain_count();
        core::HeapArray<Place> places = core::mint_heap_array_with<Place>(
            alloc, core::HeapCount<Place>::expect_fits(grains, "the places of the values of the grains fit the heap"),
            [](std::size_t) noexcept -> Place { return core::none; });
        auto [ended, filled] = core::with_mut(std::move(places), [&, this](auto run) noexcept {
            grain_places_<Value> const kept{core::detail::take_run_(run)};
            auto const keep = [&kept, &map](PoolWorker& worker, core::GrainId grain) noexcept {
                if constexpr (GivesGrainError<Given>) {
                    return ::foundation::linear::call_lent(map, worker, grain)
                        .map([&kept, grain](Value value) noexcept {
                            kept.fill(grain, std::move(value));
                            return core::Unit{};
                        });
                } else {
                    kept.fill(grain, ::foundation::linear::call_lent(map, worker, grain));
                }
            };
            return run_grains_(scope, grains, keep);
        });
        return std::move(ended).match(
            [&filled, alloc](core::Unit) noexcept {
                return Answer{core::mint_heap_array_with<Value>(
                    alloc, core::HeapCount<Value>::expect_fits(filled.size(), "the values of the grains fit the heap"),
                    [&filled](std::size_t grain) noexcept {
                        return filled.exchange(grain, Place{core::none})
                            .expect("each grain of a loop that ended well gave its value");
                    })};
            },
            [](auto stop) noexcept { return Answer{core::err(stop)}; });
    }

    // The tree of map(grain) over the grains of the plan, in grain order, or
    // no value for a plan of no grain (the determinism).  The plan holds at
    // most MaxGrains grains.  A map can give a Result: the reduce then gives the
    // error of the lowest failed grain (fixy/concurrent/GrainResults.h).  A map
    // that can wait for another grain is refused (the independent grains).  A
    // value crosses from the thread of its grain to the caller, so its slot is an
    // Atomic of the base of its bits, a word of 4 or 8 bytes: each grain stores
    // its slot with release order, and the join of the loop orders the stores
    // before the reads of the caller.
    template <std::size_t MaxGrains, std::size_t Grain, ReduceMap Map, class Combine>
    [[nodiscard]] auto reduce_grains(TaskScope const& scope, ::foundation::core::GrainPlan<Grain> plan, Map const& map,
                                     Combine combine) noexcept {
        using Given = reduce_given_t<Map>;
        using Value = grain_value_t<Given>;
        using Word = GrainWord<Value>;
        using Answer = loop_result_t<::foundation::core::Option<Value>, Given>;
        ::foundation::linear::lend_kept(map);
        constexpr ::foundation::closure::ClosureVerdict verdict = grain_verdict_<GrainDoor::ReduceGrains, Map>();
        static_assert(verdict.is_admitted(), verdict);
        std::size_t const grains = plan.grain_count();
        CRUCIBLE_PRE(grains <= MaxGrains);
        ::foundation::core::FixedArray<::foundation::core::Atomic<Word>, MaxGrains> slots{};
        auto const store = [&slots](::foundation::core::GrainId grain, Value value) noexcept {
            Word const bits = ::foundation::core::bit_cast<Word>(value);
            slots.with_element(
                ::foundation::core::Index<MaxGrains>::check(grain.raw()).expect("a grain of the plan has a slot"),
                [bits](::foundation::core::Atomic<Word>& slot) noexcept { slot.store_release(bits); });
        };
        // A copy of the map, so a map that is a function becomes a pointer to
        // it, which each thread can read.
        std::decay_t<Map> const mapper{map};
        auto const write = [store, mapper](PoolWorker& /*worker*/, ::foundation::core::GrainId grain) noexcept {
            if constexpr (GivesGrainError<Given>) {
                return ::foundation::linear::call_lent(mapper, grain).map([&store, grain](Value value) noexcept {
                    store(grain, value);
                    return ::foundation::core::Unit{};
                });
            } else {
                store(grain, ::foundation::linear::call_lent(mapper, grain));
            }
        };
        return run_grains_(scope, grains, write)
            .match(
                [&slots, &combine, grains](::foundation::core::Unit) noexcept {
                    ::foundation::core::FixedArray<Value, MaxGrains> values{};
                    for (::foundation::core::Index<MaxGrains> const at : ::foundation::core::IndexRange<MaxGrains>{}) {
                        if (at.raw() >= grains) break;
                        values.set(at, ::foundation::core::bit_cast<Value>(slots.at(at).load_acquire()));
                    }
                    ::foundation::core::View<Value const> const written =
                        values.view().window(0, grains).expect("the grains of the plan fit the slots");
                    return Answer{::foundation::core::reduce_by_tree(written, std::move(combine))};
                },
                [](auto stop) noexcept { return Answer{::foundation::core::err(stop)}; });
    }

    // Runs body(worker, span) one time for each span of the grains of the plan
    // that a member of one call of the shape takes, for a test that states the
    // shape of its call, with the reason of the test.  The spans can wait for each
    // other, as the grains of for_each_waiting_grain.  The spans of the call tile
    // the grains of the plan.  The loop gives Cancelled when the scope was
    // cancelled at its end.  A program cuts its outputs with a loop of
    // fixy/concurrent/Spawn.h, which checks the body of its caller and runs its
    // spans through run_spans_.
    template <class TestCtx, std::size_t Grain, SpanBody<PoolWorker> Body>
        requires ::fixy::thread::CtxRunsRawProbes<TestCtx>
    [[nodiscard]] ::foundation::core::Result<::foundation::core::Unit, Cancelled>
    for_each_waiting_span(TestCtx const& /*test*/, ::fixy::thread::RawProbeReason /*reason*/, TaskScope const& scope,
                          ::foundation::core::GrainPlan<Grain> plan, CallShape shape, Body const& body) noexcept {
        ::foundation::linear::lend_kept(body);
        constexpr ::foundation::closure::ClosureVerdict verdict = grain_verdict_<GrainDoor::ForEachWaitingSpan, Body>();
        static_assert(verdict.is_admitted(), verdict);
        run_call_<Body>(plan.grain_count(), shape, body, body);
        if (scope.is_cancelled(nondet_)) return ::foundation::core::err(Cancelled::by_scope);
        return ::foundation::core::Unit{};
    }

private:
    friend Pool;
    // The loops of fixy/concurrent/Spawn.h check the body of their caller, and run
    // their own spans.
    friend class ::fixy::spawn::ParallelForRunner;
    using Deque = typename Pool::Deque;
    using FrameDepth = typename Pool::FrameDepth;
    using Seat = typename Pool::Seat;

    PoolWorker(Pool const& pool, ::foundation::effects::cap::Nondet nondet, std::uint32_t index,
               typename Deque::OwnerEnd& end, Seat& seat) noexcept
        : pool_{pool}, end_{end}, seat_{seat}, nondet_{nondet}, index_{index} {}

    // The join of two halves that pass the closure check of the policy.  The slot
    // of the job asks the check of a job in its constraint, so a refused half
    // stops here, and its one error names the capture.
    template <::foundation::closure::DoorPolicy Policy, class A, class B>
    [[nodiscard]] join_value_t<PoolWorker, A, B> join_as_(A&& a, B&& b) noexcept {
        using Values = join_value_t<PoolWorker, A, B>;
        ::foundation::linear::lend_kept(a);
        ::foundation::linear::lend_kept(b);
        constexpr ::foundation::closure::ClosureVerdict verdict =
            ::foundation::closure::check_closure(^^A, Policy, "join");
        static_assert(verdict.is_admitted(), verdict);
        constexpr ::foundation::closure::ClosureVerdict far_verdict =
            ::foundation::closure::check_closure(^^B, Policy, "join");
        static_assert(far_verdict.is_admitted(), far_verdict);
        if constexpr (far_verdict.is_admitted()) {
            static_assert(::foundation::core::EndNoChannelOfAnother<A, B>,
                          "join: " CRUCIBLE_CHANNEL_OF_ANOTHER_BODY_REFUSAL);
            A left{static_cast<A&&>(a)};
            JoinHalf<B, PoolWorker> right{static_cast<B&&>(b)};
            if constexpr (std::is_void_v<Values>) {
                static_cast<void>(run_halves_(left, right));
            } else {
                half_value_t<A, PoolWorker> first = run_halves_(left, right);
                return Values{std::move(first), std::move(right).take_value()};
            }
        } else {
            ::foundation::core::unreachable();
        }
    }

    // The value of a call of a half, or Unit for a half that gives nothing.
    template <class A>
    [[nodiscard]] half_value_t<A, PoolWorker> call_half_(A& a) noexcept {
        if constexpr (std::is_void_v<::foundation::linear::lent_result_t<A&, PoolWorker&>>) {
            ::foundation::linear::call_lent(a, *this);
            return ::foundation::core::Unit{};
        } else {
            return ::foundation::linear::call_lent(a, *this);
        }
    }

    // Runs both halves and gives the value of a.  The value of b then stands in b
    // (the join, the life of a published job).
    template <class A, class B>
    [[nodiscard]] half_value_t<A, PoolWorker> run_halves_(A& a, JoinHalf<B, PoolWorker>& b) noexcept {
        if (FrameDepth::check(depth_).is_none()) [[unlikely]] {
            half_value_t<A, PoolWorker> first = call_half_(a);
            b(*this);
            return first;
        }
        // The check above proves that depth_ is below the depth of the deque,
        // so the mask gives depth_ itself.  The mask takes no Fmt, so an
        // instantiation of the join evaluates no constant text of its own.
        FrameDepth const depth = FrameDepth::mask(depth_);
        pool_.publish_job(*this, depth, b);
        ++depth_;
        // A deque that held a job before the push means the searchers did not
        // take it, so the post wakes a sleeper (wakes_of_post).
        QueueBefore const before = end_.empty_approx(nondet_) ? QueueBefore::empty : QueueBefore::holding;
        if (end_.push_bottom(TaskIndex{static_cast<std::uint32_t>(depth.raw())}).is_err()) [[unlikely]]
            ::foundation::core::fatal("a deque of a worker holds each frame below its depth");
        pool_.post_from(*this, before);
        half_value_t<A, PoolWorker> first = call_half_(a);
        bool const is_own = end_.pop_bottom().match(
            [depth](TaskIndex popped) noexcept {
                CRUCIBLE_FATAL_INVARIANT(static_cast<std::size_t>(popped) == depth.raw());
                return true;
            },
            []() noexcept { return false; });
        if (is_own) {
            b(*this);
        } else {
            pool_.wait_stolen(*this, depth);
        }
        --depth_;
        return first;
    }

    // The grains [0, grains) as one call of the shape (the grains):
    // body(worker, span) runs one time for each span that a member of the call
    // takes.  A call of one range, and a call of a worker at the
    // depth of its deque, runs the whole span inline.  Held is the type of the
    // body in the call, which the call builds from the parts.  It gives the
    // same grains as body.
    template <class Held, class Body, class... Parts>
    void run_call_(std::size_t grains, CallShape shape, Body const& body, Parts&... parts) noexcept {
        if (grains == 0) return;
        CRUCIBLE_PRE(grains <= kMostCallGrains);
        std::uint32_t const ranges =
            ::foundation::core::min(pool_.count_call_ranges(*this, grains), shape.most_ranges.raw());
        if (ranges < 2 || FrameDepth::check(depth_).is_none()) {
            ::foundation::linear::call_lent(
                body, *this, GrainSpan{::foundation::core::GrainId{0}, ::foundation::core::GrainId{grains}});
            return;
        }
        pool_.template run_call<Held>(*this, grains, CallShape{.most_ranges = RangeCount{ranges}, .order = shape.order},
                                      parts...);
    }

    // The doors of the grains, whose names the refusal of a body gives.
    enum class GrainDoor : std::uint8_t {
        ForEachGrain = 0,
        ForEachWaitingGrain = 1,
        MapGrains = 2,
        ReduceGrains = 3,
        ForEachWaitingSpan = 4,
        RunSpans = 5,
    };
    [[nodiscard]] static consteval ::foundation::core::TextView name_of_(GrainDoor door) noexcept {
        switch (door) {
            case GrainDoor::ForEachGrain:
                return "for_each_grain";
            case GrainDoor::ForEachWaitingGrain:
                return "for_each_waiting_grain";
            case GrainDoor::MapGrains:
                return "map_grains";
            case GrainDoor::ReduceGrains:
                return "reduce_grains";
            case GrainDoor::ForEachWaitingSpan:
                return "for_each_waiting_span";
            case GrainDoor::RunSpans:
            default:
                return "a loop of a pool";
        }
    }

    // The verdict of the policy of the door on a body.  Each door asserts it itself, so the
    // compiler stops at a refused body, and gives no second error for the job of the body.
    template <GrainDoor Door, class Body>
    [[nodiscard]] static consteval ::foundation::closure::ClosureVerdict grain_verdict_() noexcept {
        constexpr bool can_wait = Door == GrainDoor::ForEachWaitingGrain || Door == GrainDoor::ForEachWaitingSpan
                               || Door == GrainDoor::RunSpans;
        return ::foundation::closure::check_closure(^^Body const&, can_wait ? grain_job_policy : pool_grain_policy,
                                                    name_of_(Door));
    }

    // The places of the values of the grains of map_grains, one for each grain.  The
    // members of the loop fill them through a reference to const at the same time.  The
    // words of the ranges give each grain to one member (fixy/concurrent/RangeCall.h), and
    // a member fills only the place of a grain that it runs, one time.  So no two threads
    // write one place, and the class states shareable{} (foundation/Transfer.h).  The run
    // lies in the frame of map_grains, which waits until each grain ended.
    template <class Value>
    struct[[= ::foundation::transfer::shareable{}]] grain_places_ {
        ::foundation::core::View<::foundation::core::Option<Value>> places{};

        void fill(::foundation::core::GrainId grain, Value&& value) const noexcept {
            *places.get(grain.raw()).expect("each grain of the plan has a place") =
                ::foundation::core::Option<Value>::some(static_cast<Value&&>(value));
        }
    };

    // The spans of a loop of fixy/concurrent/Spawn.h, whose body the loop checked before:
    // body(worker, span) one time for each span that a member of one call of the shape
    // takes.
    template <std::size_t Grain, SpanBody<PoolWorker> Body>
    void run_spans_(::foundation::core::GrainPlan<Grain> plan, CallShape shape, Body const& body) noexcept {
        ::foundation::linear::lend_kept(body);
        constexpr ::foundation::closure::ClosureVerdict verdict = grain_verdict_<GrainDoor::RunSpans, Body>();
        static_assert(verdict.is_admitted(), verdict);
        run_call_<Body>(plan.grain_count(), shape, body, body);
    }

    // The body of the call of a loop, which runs the body of a grain for each grain of a
    // span: for a body that cannot fail and for one that can.  Grain is the type of the body
    // of a grain, or a reference to a const one.
    template <class Grain>
    struct GrainsOf final {
        TaskScope const& scope;
        Grain body;

        void operator()(PoolWorker& worker, GrainSpan span) const noexcept { worker.run_span_(scope, span, body); }
    };
    template <class Error, class Grain>
    struct FailingGrainsOf final {
        TaskScope const& scope;
        LowestFailure<Error>& failure;
        Grain body;

        void operator()(PoolWorker& worker, GrainSpan span) const noexcept {
            worker.run_failing_span_(scope, failure, span, body);
        }
    };

    // The body of a grain in the body of the call of a loop.  A small one is there by value, so
    // the line of the call holds it too (the line of a call of fixy/concurrent/RangeCall.h),
    // and each other one is there by its address.  OtherBytes are the bytes beside it: the
    // count of the ranges and the addresses of the scope and of the lowest failure.
    template <class Body, std::size_t OtherBytes>
    using HeldGrain = std::conditional_t<FitsCallLine<Body, OtherBytes>, Body, Body const&>;

    // The call of a loop.  A call that runs inline uses the body of a grain in its place, and
    // copies nothing.
    template <class Body>
    void run_each_(TaskScope const& scope, std::size_t grains, Body const& body) noexcept {
        run_call_<GrainsOf<HeldGrain<Body, 2 * sizeof(void*)>>>(
            grains, kEachMember, GrainsOf<Body const&>{.scope = scope, .body = body}, scope, body);
    }
    template <class Error, class Body>
    void run_each_failing_(TaskScope const& scope, LowestFailure<Error>& failure, std::size_t grains,
                           Body const& body) noexcept {
        run_call_<FailingGrainsOf<Error, HeldGrain<Body, 3 * sizeof(void*)>>>(
            grains, kEachMember, FailingGrainsOf<Error, Body const&>{.scope = scope, .failure = failure, .body = body},
            scope, failure, body);
    }

    // One call that runs body(worker, grain) for each of the grains, in ranges over each
    // member that can take one.  The result tells how the loop ended.  This function and the
    // two span functions are hot, so GCC 16 aligns the loop over the grains.  With an empty
    // body, a loop that lies in two cache lines takes two times as long as one in one line.
    template <class Body>
    [[nodiscard, gnu::hot]] loop_result_t<::foundation::core::Unit, grain_given_t<Body, PoolWorker>>
    run_grains_(TaskScope const& scope, std::size_t grains, Body const& body) noexcept {
        using Given = grain_given_t<Body, PoolWorker>;
        using Answer = loop_result_t<::foundation::core::Unit, Given>;
        if constexpr (GivesGrainError<Given>) {
            using Stop = GrainStop<grain_error_t<Given>>;
            CRUCIBLE_PRE(grains <= kMostFailingGrains);
            LowestFailure<grain_error_t<Given>> failure{};
            run_each_failing_(scope, failure, grains, body);
            if (scope.is_cancelled(nondet_)) return Answer{::foundation::core::err(Stop{Cancelled::by_scope})};
            return failure.read().match(
                [](GrainFailure<grain_error_t<Given>> lowest) noexcept {
                    return Answer{::foundation::core::err(Stop{lowest})};
                },
                []() noexcept { return Answer{::foundation::core::Unit{}}; });
        } else {
            run_each_(scope, grains, body);
            if (scope.is_cancelled(nondet_)) return Answer{::foundation::core::err(Cancelled::by_scope)};
            return Answer{::foundation::core::Unit{}};
        }
    }

    // The grains of a span in order (the scope): a grain reads the cancel of
    // the scope at its start.
    template <class Body>
    [[gnu::hot]] void run_span_(TaskScope const& scope, GrainSpan span, Body const& body) noexcept {
        for (std::size_t grain = span.first().raw(); grain < span.end().raw(); ++grain) {
            if (scope.is_cancelled(nondet_)) return;
            ::foundation::linear::call_lent(body, *this, ::foundation::core::GrainId{grain});
        }
    }

    // The same for a body that can fail.  The grains of a span go up, so the first grain
    // above the lowest failed one ends the span.
    template <class Error, class Body>
    [[gnu::hot]] void run_failing_span_(TaskScope const& scope, LowestFailure<Error>& failure, GrainSpan span,
                                        Body const& body) noexcept {
        for (std::size_t at = span.first().raw(); at < span.end().raw(); ++at) {
            ::foundation::core::GrainId const grain{at};
            if (scope.is_cancelled(nondet_) || failure.stops(grain)) return;
            ::foundation::linear::call_lent(body, *this, grain)
                .match([](::foundation::core::Unit) noexcept {},
                       [&failure, grain](Error error) noexcept { failure.note(GrainFailure<Error>{grain, error}); });
        }
    }

    Pool const& pool_;
    typename Deque::OwnerEnd& end_;
    // The seat of the member in the roster, the one right of this thread to
    // park on the slot of the member.  The seat of a worker that runs alone
    // is empty, because such a worker never waits.
    Seat& seat_;
    // The bare tag of Nondet of the pool, for the snapshots of the deque and
    // the reads of the scope.
    ::foundation::effects::cap::Nondet const nondet_;
    // The index of the member that runs this worker, or kAlone of the pool for
    // a worker that runs alone.  Only the pool reads it, and each door of the
    // pool that takes it, such as the door of a deque and of a frame, is
    // private and checks it against the count of the members.
    std::uint32_t index_ = 0;
    // The count of the frames that this worker pushed and did not finish.
    std::uint32_t depth_ = 0;
    // The ticket of the last call that this member left while other members still ran it, or
    // none (the stay of a member).
    ::foundation::core::Option<Ticket> left_ticket_{};
    // The control of the register of the thread of this worker, which its jobs
    // carry (the mode of a job).
    ::foundation::os::FpThreadControl fp_control_{};
    // The seal refuses each byte route, so only the pool builds a worker.
    [[no_unique_address]] ::foundation::lifetime::byte_seal seal_{};
};

// The pool (the join, the workers, the caller slots, the doors of the pool).
// The workers have the indexes [0, workers()), and caller slot s has the
// index workers() + s.
template <std::size_t MaxWorkers, std::size_t MaxCallers>
class[[= ::foundation::transfer::synchronized{}]] WorkerPool
    : ::foundation::Pinned<WorkerPool<MaxWorkers, MaxCallers>> {
    static_assert(MaxWorkers >= 1 && MaxWorkers + MaxCallers <= 1023,
                  "a pool holds its workers and its caller slots in one SleepRoster, which holds at most 1023 slots");

public:
    // The frames that one worker can hold at a time: the depth of its deque.
    static constexpr std::size_t kDepth = 32;
    // The workers and the caller slots: each one has a deque, the frames and
    // a slot of the roster.
    static constexpr std::size_t kMembers = MaxWorkers + MaxCallers;
    // The most time that one side of a join or of a call waits hot for the other
    // side: a joiner and a caller between two jobs before they park in the roster
    // (the wait of a joiner), and a member that left a call which still runs (the
    // stay of a member).  The basis is a join whose stolen half takes a fixed time,
    // on four free cores of an EPYC 9754 (2026-12-30).  A spin of 10 us is too
    // short: the joiner notices the end of a half of 25 us after 8.8 us, and after
    // 0.3 us with this one.  A spin of 50 us gains for a half of 40 to 60 us, but
    // then a longer half costs the joiner 73 us of its core and not 43, and it
    // notices the end no earlier.
    using PeerSpin = SpinFor<20_us>;
    static constexpr ::fixy::time::SpinBudget kPeerSpin{PeerSpin::time.nanoseconds};
    // The most workers of a pool whose workers spin before a park (the spin of
    // fixy/concurrent/SleepRoster.h).  Each worker of a larger pool parks right
    // after its search.  The basis is the near walk of
    // bench/bench_pool_scaling.cpp on the shared cores of the bench VM luks-a,
    // on 2026-12-22, three rounds with the spin and without it.  With a caller
    // and 15 workers, a walk that follows the last one within 10 us takes 16 to
    // 43 % less time with the spin.  With a caller and 31, 55 or 103 workers, a
    // walk that follows after 5 to 20 us takes up to 88 % more.  With a caller
    // and 23 workers it takes 49 % more after 5 us and 25 % less after 10 us.
    // No count from 16 to 22 workers is measured.
    static constexpr std::size_t kMostSpinningWorkers = 16;

    using Worker = PoolWorker<MaxWorkers, MaxCallers>;
    using Deque = ChaseLevDeque<TaskIndex, kDepth>;
    // The depth of a frame of a worker: an index below the depth of its deque.
    using FrameDepth = ::foundation::core::Index<kDepth>;
    using Seat = typename SleepRoster<kMembers>::Seat;

    // Takes the key of the futex call and the bare tags of Nondet and Alloc
    // from the context (the gate), and a copy of the plan of the workers (the
    // plan).  The tag of Alloc is the capability of the flush of the outbox
    // at each park and at the end of a caller run.  Only an owner of a pool
    // builds the key (the doors of the pool).
    // The owner also tells if each member has a CPU of its own (MemberCpus).
    template <class Ctx>
        requires CtxRunsWorkerPool<Ctx>
    WorkerPool(PoolKey<MaxWorkers, MaxCallers> /*key*/, Ctx const& ctx, WorkerPlan<MaxWorkers> const& plan,
               MemberCpus cpus = MemberCpus::shared) noexcept
        : plan_{plan},
          roster_{roster_of_(plan_, park_budget_of_(ctx, plan_, cpus), stay_budget_of_(ctx, plan_, cpus))},
          stealers_{stealers_of_(plan_.count() + MaxCallers)},
          key_{::fixy::mint_grant_key<::fixy::atom::syscall::SyscallId::futex>(ctx)},
          nondet_{::foundation::effects::extract_bare_from_ctx<::foundation::effects::Effect::Nondet>(ctx)},
          alloc_{::foundation::effects::extract_bare_from_ctx<::foundation::effects::Effect::Alloc>(ctx)},
          workers_{
              ::foundation::core::narrow<std::uint32_t>(plan_.count()).expect("a plan holds at most 1023 workers")},
          cpus_{cpus} {}

    WorkerPool(WorkerPool const&) = delete("each worker borrows the pool at one address");
    WorkerPool& operator=(WorkerPool const&) = delete("each worker borrows the pool at one address");

    [[nodiscard]] std::uint32_t workers() const noexcept { return workers_; }

    // The steals that the workers made, for a test and a bench: the sum of
    // the shards of each thread.  The read takes the bare tag of Nondet.
    [[nodiscard]] std::uint64_t count_steals(::foundation::effects::cap::Nondet nondet) const noexcept {
        return steals_.read(nondet);
    }

    // The futex wakes that the pool made, for a test and a bench.  The read
    // takes the bare tag of Nondet.
    [[nodiscard]] std::uint64_t count_wakes(::foundation::effects::cap::Nondet nondet) const noexcept {
        return roster_.count_wakes(nondet);
    }

    // The budget of the spin of a worker before its park, for a test and a
    // bench: the zero budget for more than kMostSpinningWorkers workers.
    [[nodiscard]] ::foundation::os::WaitBudget park_budget() const noexcept { return roster_.budget(); }

    // The budget of the stay of a member, for a test and a bench: the zero budget
    // when no member stays (the stay of a member).
    [[nodiscard]] ::foundation::os::WaitBudget stay_budget() const noexcept { return roster_.stay_budget(); }

    // The life of the thread of a worker other than the caller (the workers).
    // The thread holds the deque and the seat of the worker for its life.
    void serve_worker(std::uint32_t index) const noexcept {
        auto ends = mint_chase_lev_ends(deque_(index));
        Seat seat = roster_.claim_seat(RosterWorker{index});
        Worker self{*this, nondet_, index, ends.owner, seat};
        serve_(self);
        ::foundation::linear::drop(std::move(seat));
        ::foundation::linear::drop(std::move(ends.owner));
    }

    // The life of the caller as worker 0: it runs the body, then stops the
    // workers (the workers).
    template <class Body>
        requires PoolRunBody<Body, Worker>
    [[nodiscard]] auto serve_caller(Body& body) const noexcept {
        auto result = run_as_member_(0, body);
        stop();
        return result;
    }

    // The life of a caller that is no worker of the pool (the caller slots):
    // it claims a free slot, runs the body as the worker of the slot, and
    // frees the slot.  A caller that finds each slot claimed runs the body
    // alone on its own thread, with no wait.  Complexity: the body, and at
    // most one try of the claim for each change of a word of the claims.
    template <class Ctx, class Body>
        requires CtxVisitsPool<Ctx> && PoolRunBody<Body, Worker>
    [[nodiscard]] auto serve_visitor(Ctx const& ctx, Body& body) const noexcept {
        static_assert(MaxCallers >= 1, "a visitor of a pool claims a caller slot, so the pool holds one");
        static_cast<void>(ctx);
        ::foundation::core::Option<CallerSlot> claimed = claimed_slots_.claim_first_absent();
        if (claimed.is_none()) return run_alone_(body);
        CallerSlot const slot = std::move(claimed).expect("a claimed caller slot");
        auto result = run_as_member_(workers_ + static_cast<std::uint32_t>(slot.raw()), body);
        claimed_slots_.reset(slot);
        return result;
    }

    // Runs the body alone on the calling thread, as a caller that finds each
    // slot claimed does (the caller slots).  It claims no slot and posts no
    // job, so no worker of the pool sees the run, and each join and each
    // split runs inline.  The door of a caller that must not reach the
    // workers, such as a caller in a child of a fork, where the workers run
    // only in the parent (fixy/concurrent/PoolHost.h).  Complexity: the body.
    template <class Body>
        requires PoolRunBody<Body, Worker>
    [[nodiscard]] auto serve_alone(Body& body) const noexcept {
        return run_alone_(body);
    }

    // Stops each worker: a worker that ends its job finds the stop in its
    // next search.  A second stop does nothing more.
    void stop() const noexcept {
        static_cast<void>(stop_mark_.try_advance(1));
        roster_.wake_each(key_);
    }

    // The doors of a join of a worker (the join).  publish_job puts the job of
    // the frame of a depth of the worker, on the thread of the worker, which
    // owns the deque of the frame.  post_from posts the push of the worker to
    // the roster, with the state of its deque before the push (wakes_of_post
    // of fixy/concurrent/SleepRoster.h).  wait_stolen helps and waits until the thief of the frame
    // opened its latch (the wait of a joiner), then rearms the latch.  Each
    // door takes the worker of its caller, which only the pool builds, and
    // reads the index of the worker from it (the doors of the pool).  The
    // worker of its thread owns its deque, so the proof of the publisher of a
    // frame of the worker comes only from the worker.
    template <class Body>
        requires HalfJobBody<Body, Worker>
    void publish_job(Worker& self, FrameDepth depth, JoinHalf<Body, Worker>& half) const noexcept {
        ::foundation::SoleWriterProof<WorkerPool, FramePublisher> const proof{};
        frame_(self.index_, depth).publish(typename JobFrame::PublishKey{proof}, half, self.fp_control_.current());
    }
    void post_from(Worker const& self, QueueBefore before) const noexcept {
        roster_.post(key_, ::foundation::core::Option<RosterWorker>::some(RosterWorker{self.index_}), PostedJobs{1},
                     before);
    }
    void wait_stolen(Worker& self, FrameDepth depth) const noexcept {
        JobFrame const& frame = frame_(self.index_, depth);
        ::foundation::SoleWriterProof<WorkerPool, FrameWaiter> const proof{};
        typename JobFrame::WaitKey const key{proof};
        if (!spin_while_helping_(self, frame, key) && frame.try_mark_parked(key)) wait_in_roster_(self, frame, key);
        frame.rearm(key);
    }

    // The doors of a grain loop of a worker (the grains).  count_call_ranges
    // gives the ranges of a call of grains grains: one for each member that
    // can take a range, and at most one for each grain.  run_call runs a call
    // of the shape, of exactly its most ranges and in its order of the
    // members, with the worker as its caller, at the depth of the
    // worker, which the worker checked (the life of a call of
    // fixy/concurrent/RangeCall.h).  It opens the call and its slot, posts
    // the ticket of each range after range 0, runs range 0 and
    // the backs of the other ranges, takes back each ticket that no member
    // took, and waits until each ticket of the call settled.  body(worker,
    // span) runs one time for each span that a member takes.  Complexity:
    // O(workers) for the map and the posts, and the grains.
    [[nodiscard]] std::uint32_t count_call_ranges(Worker const& self, std::size_t grains) const noexcept {
        std::uint32_t const members = self.index_ < workers_ ? workers_ : workers_ + 1;
        return grains < members ? static_cast<std::uint32_t>(grains) : members;
    }
    template <class SpanBody, class... Parts>
    void run_call(Worker& self, std::size_t grains, CallShape shape, Parts&... parts) const noexcept {
        // The worker checked that its depth is below the depth of the deque,
        // so the mask gives the depth itself.  The mask takes no Fmt, so an
        // instantiation of the call evaluates no constant text of its own.
        FrameDepth const depth = FrameDepth::mask(self.depth_);
        CallSlot& slot = call_slot_(self.index_, depth);
        RangeCall<kMembers, SpanBody> call{grains, shape.most_ranges.raw(), parts...};
        // The pool mints the proof of the opener only here, on the thread of
        // the member of the slot, at the depth of the member.
        ::foundation::SoleWriterProof<WorkerPool, CallOpener> const proof{};
        slot.open(typename CallSlot::OpenKey{proof}, call, shape.most_ranges.raw() - 1, self.fp_control_.current());
        ++self.depth_;
        PostedTickets const posted = post_tickets_(self.index_, depth, shape, slot);
        call.run_member(self, 0);
        take_back_tickets_(self.index_, depth, posted, slot);
        wait_call_(self, slot);
        --self.depth_;
    }

private:
    // The frame of one depth of one worker (the join).  The pool mints the
    // proof of the publisher only in publish_job, on the thread of the owner of
    // the deque of the frame, and the proof of the thief only in run_stolen_,
    // after the steal of the depth of the frame, which one thief wins.  It
    // mints the proof of the waiter only in wait_stolen, on the thread of the
    // joiner of the frame.
    using JobFrame = ::fixy::concurrent::JobFrame<Worker, WorkerPool>;

    // The slot of the call of one depth of one member (the grains), and what a
    // member that took a ticket gives its job.
    using CallArg = RangeArg<Worker>;
    using CallSlot = RangeSlot<CallArg, WorkerPool>;

    // A ticket that a call posted: the member of its mailbox and its range.
    struct PostedTicket {
        std::uint32_t member = 0;
        std::uint32_t range = 0;
    };
    using PostedTickets = ::foundation::core::FixedList<PostedTicket, kMembers>;

    // A job that a search took: the victim and the depth of its frame.
    struct StolenJob {
        std::uint32_t victim = 0;
        FrameDepth depth{::foundation::core::index<0>()};
    };

    // The help that a search of a member found: a job or a ticket of a call.
    using HelpStep = ::foundation::core::OneOf<StolenJob, Ticket>;

    // What a search through the roster found: help, or the end of the wait of
    // the member (help_until_).
    struct WaitEnd {};
    using WaitStep = ::foundation::core::OneOf<HelpStep, WaitEnd>;

    // The deque of a worker and the frame of a depth of a worker.  The rows
    // are shared rows of foundation/core/SharedRow.h: the workers share a
    // deque and a frame by design, so a row gives a reference that the life
    // of a worker keeps, such as the binding of the owner end of a deque.
    // The index is checked, so no reference leaves the row.
    [[nodiscard]] Deque& deque_(std::uint32_t worker) const noexcept {
        return deques_.at(
            ::foundation::core::Index<kMembers>::check(worker).expect("a worker of the pool has a deque"));
    }
    [[nodiscard]] JobFrame& frame_(std::uint32_t worker, FrameDepth depth) const noexcept {
        return frames_.at(
            ::foundation::core::Index<kMembers * kDepth>::check(std::size_t{worker} * kDepth + depth.raw())
                .expect("a frame of a worker of the pool has a slot"));
    }
    [[nodiscard]] CallSlot& call_slot_(std::uint32_t member, FrameDepth depth) const noexcept {
        return call_slots_.at(
            ::foundation::core::Index<kMembers * kDepth>::check(std::size_t{member} * kDepth + depth.raw())
                .expect("a call of a member of the pool has a slot"));
    }
    [[nodiscard]] Mailbox& mailbox_(std::uint32_t worker) const noexcept {
        return mailboxes_.at(
            ::foundation::core::Index<MaxWorkers>::check(worker).expect("a worker of the pool has a mailbox"));
    }

    // The ticket of the mailbox of a member, or no value.  A caller slot has
    // no mailbox: the map names only workers.
    [[nodiscard]] ::foundation::core::Option<Ticket> take_ticket_(std::uint32_t member) const noexcept {
        if (member >= workers_) return ::foundation::core::none;
        return mailbox_(member).take();
    }

    // The ticket of the mailbox of another worker, from the worker after the
    // member on, or no value (the tickets of others).  Complexity: one load
    // for each worker.
    [[nodiscard]] ::foundation::core::Option<Ticket> take_other_ticket_(std::uint32_t member) const noexcept {
        ::foundation::core::Option<Ticket> ticket{};
        for (std::uint32_t step = 1; step <= workers_ && ticket.is_none(); ++step) {
            std::uint32_t const other = (member + step) % workers_;
            if (other != member) ticket = mailbox_(other).take();
        }
        return ticket;
    }

    // Visits the members of the map of the caller in the order of the call,
    // until visit gives false (the map of fixy/concurrent/RangeCall.h).
    //
    // MemberOrder::near: a worker visits the other workers in its steal order,
    // each one time.  A caller slot visits each worker one time, from the first
    // worker of its slot on (first_worker_of_slot of
    // fixy/concurrent/WorkerPlan.h), so the calls of some callers with few
    // ranges name different workers.
    //
    // MemberOrder::spread: the order of the plan that spreads a call over the
    // dies, after the place of the caller.  A caller slot has the place of the
    // first worker of its slot, so that worker comes last.  Else the die of the
    // caller has one member more than the other dies.  A plan that knows no die
    // and no L3 group gives the near order.
    //
    // The map depends on the caller and on the order alone.  Complexity:
    // O(workers).
    template <class Visit>
    void visit_call_members_(std::uint32_t caller, MemberOrder order, Visit const& visit) const noexcept {
        bool const is_slot = caller >= workers_;
        std::uint32_t const first =
            is_slot ? first_worker_of_slot(CallerSlotId{caller - workers_}, WorkerCount{workers_}).raw() : caller;
        bool const is_spread = order == MemberOrder::spread && plan_.spread().size() != 0;
        if (is_slot || is_spread) {
            for (std::uint32_t step = 0; step < workers_; ++step) {
                std::uint32_t const next = first + step < workers_ ? first + step : first + step - workers_;
                std::uint32_t const member =
                    is_spread ? pick_spread_member(plan_.spread(), RosterWorker{first}, step).raw() : next;
                if (member != caller && !::foundation::linear::call_lent(visit, member)) return;
            }
            return;
        }
        using ::fixy::topology::StealStep;
        ::foundation::core::BitSet<MaxWorkers> seen{};
        auto const visit_victim = [caller, &seen, &visit](VictimWorker victim) noexcept {
            std::uint32_t const member = victim.worker.raw();
            ::foundation::core::Index<MaxWorkers> const key =
                ::foundation::core::Index<MaxWorkers>::check(member).expect("a victim is a worker of the plan");
            if (member == caller || seen.test(key)) return StealStep::next;
            seen.set(key);
            return ::foundation::linear::call_lent(visit, member) ? StealStep::next : StealStep::stop;
        };
        plan_.visit_victims(::foundation::core::Option<RosterWorker>::some(RosterWorker{caller}), visit_victim);
    }

    // Posts the ticket of each range after range 0 to the mailbox of the
    // member that the map names for it, then wakes the members (the map).  A
    // full mailbox keeps the ticket of another call.  The ticket that it
    // refused then goes to the next members of the map, after the members
    // that the map names for the other ranges, so those ranges keep their
    // members.  Each member gets at most one try, and a ticket that no mailbox
    // takes leaves its range to the takes from its back.
    //
    // Each ticket goes into its mailbox before the first wake.  A wake of a
    // parked member is a system call, and a member that still searches takes
    // its ticket with no wake.  So a searching member starts at once, and
    // does not wait behind the wakes of the members before it, run out of its
    // rounds of search, and park, so that the next call wakes it again.
    // Complexity: O(workers).
    [[nodiscard]] PostedTickets post_tickets_(std::uint32_t caller, FrameDepth depth, CallShape shape,
                                              CallSlot& slot) const noexcept {
        using RangeKey = ::foundation::core::Index<kMembers>;
        std::uint32_t const ranges = shape.most_ranges.raw();
        PostedTickets posted{};
        ::foundation::core::BitSet<kMembers> refused{};
        auto const post_or_keep = [this, caller, depth, &posted, &refused](std::uint32_t member,
                                                                           RangeKey range) noexcept {
            if (mailbox_(member).try_post(Ticket::of(caller, depth.raw(), range.raw()))) {
                PostedTicket const ticket{.member = member, .range = static_cast<std::uint32_t>(range.raw())};
                static_cast<void>(posted.append(ticket).expect("a call posts one ticket for each member"));
            } else {
                refused.set(range);
            }
        };
        std::uint32_t range = 1;
        auto const visit = [ranges, &range, &refused, &post_or_keep](std::uint32_t member) noexcept {
            if (range < ranges) {
                post_or_keep(member, RangeKey::check(range).expect("a call has at most one range for each member"));
                ++range;
            } else {
                for (RangeKey const waiting : refused.take_lowest()) {
                    post_or_keep(member, waiting);
                }
            }
            return range < ranges || refused.size() != 0;
        };
        visit_call_members_(caller, shape.order, visit);
        // The count of the call holds a part for each range after range 0, so the
        // caller settles each ticket that it did not post.
        std::size_t const unposted = ranges - 1 - posted.size();
        if (unposted != 0) static_cast<void>(slot.settle(unposted));
        if (roster_.announce_jobs()) wake_for_tickets_(caller, depth, posted);
        return posted;
    }

    // Wakes the members for the posted tickets of a call when some member
    // sleeps (the tickets of others): each named worker that sleeps, and one
    // sleeper for each ticket that lies in the mailbox of a worker which runs
    // other work.  The caller posted its tickets before the fence of the
    // announce, so a worker with a clear mark comes to its ticket.  The fence
    // here lets that worker see the sleepers that the announce counted.  The
    // call runs only when a member sleeps, and a futex wake follows it most
    // often, so the fence is no part of the path of a call in a short loop.
    // Complexity: O(ranges).
    void wake_for_tickets_(std::uint32_t caller, FrameDepth depth, PostedTickets const& posted) const noexcept {
        ::foundation::core::fence_seq_cst();
        std::uint32_t open = 0;
        for (PostedTicket const& ticket : posted) {
            if (roster_.wake_sleeper(key_, RosterWorker{ticket.member})) continue;
            Mailbox const& mailbox = mailbox_(ticket.member);
            if (mailbox.is_marked_running() && mailbox.holds(Ticket::of(caller, depth.raw(), ticket.range))) ++open;
        }
        if (open != 0) roster_.wake_sleepers(key_, RosterWorker{caller}, PostedJobs{open});
    }

    // A member whose wide search found an end: wakes one sleeper when it leaves
    // a ticket in the mailbox of a worker that runs work (the tickets of
    // others).  A ticket of a worker with a clear mark needs no wake from here.
    // Such a worker searches, and its own mailbox comes first.  Or it took other
    // work and did not set its mark yet, and then its second read of the mailbox
    // in start_run_ wakes a sleeper.  So this look and wake_for_tickets_ both
    // rely on that second read.  Two members of one call often find their
    // tickets at the same time, and a wake of a third member would delay the
    // first grain of one of them by the time of a system call.
    //
    // When members share a CPU, a worker that searches can wait behind another
    // member for its CPU.  Then the look wakes a sleeper for each left ticket,
    // whatever the mark tells (MemberCpus).
    //
    // A ticket of a worker whose wake is on its way needs no other wake, because
    // that worker looks for it first.  Complexity: one load, and one load for
    // each worker while a member sleeps.
    //
    // The rule prevents this order of steps, which most runs never show
    // (test/model/test_model_pool_tickets.cpp shows it):
    //   1. Worker A is busy, and B and C sleep.  Call 1 posts its ticket to A
    //      and wakes B for it.
    //   2. Before B runs, call 2 posts its ticket to B.  B is out of the
    //      sleeper map and its mark is clear, so call 2 wakes nobody.
    //   3. B wakes and takes the ticket of call 2 from its own mailbox.
    // With no look, the ticket of call 1 waits for A while C sleeps.
    void wake_for_a_left_ticket_(std::uint32_t member) const noexcept {
        if (roster_.counts(nondet_).sleeping == 0) return;
        for (std::uint32_t worker = 0; worker < workers_; ++worker) {
            Mailbox const& mailbox = mailbox_(worker);
            bool const needs_another = cpus_ == MemberCpus::shared || mailbox.is_marked_running();
            if (needs_another && mailbox.has_ticket() && !roster_.is_waking(RosterWorker{worker}, nondet_)) {
                roster_.wake_sleepers(key_, RosterWorker{member}, PostedJobs{1});
                return;
            }
        }
    }

    // The mark of a worker that runs work (the tickets of others).  start_run_
    // sets the mark, runs a fence, and wakes one sleeper for a ticket that came
    // to the mailbox before its caller could read the mark.  end_run_ clears
    // the mark.  Both change the mark only at depth 0: a worker that waits
    // inside its work keeps the mark.  A caller slot has no mailbox and no
    // mark.
    //
    // The second read of the mailbox prevents this order of steps.  Its time
    // window is some nanoseconds, so no test with threads shows it, and
    // test/model/test_model_pool_tickets.cpp does:
    //   1. Worker A takes work, and its mark is still clear.  B sleeps.
    //   2. A call posts its ticket to A.  It reads the clear mark, expects A to
    //      come to its mailbox, and wakes nobody.
    //   3. A sets its mark and runs its work, which can take long.
    // With no second read, the ticket waits for A while B sleeps.
    [[nodiscard]] bool is_in_loop_(Worker const& self) const noexcept {
        return self.depth_ == 0 && self.index_ < workers_;
    }
    void start_run_(Worker const& self) const noexcept {
        if (!is_in_loop_(self)) return;
        Mailbox& own = mailbox_(self.index_);
        own.mark_running();
        ::foundation::core::fence_seq_cst();
        if (own.has_ticket()) roster_.wake_sleepers(key_, RosterWorker{self.index_}, PostedJobs{1});
    }
    void end_run_(Worker const& self) const noexcept {
        if (is_in_loop_(self)) mailbox_(self.index_).clear_running();
    }

    // Takes back each posted ticket that no member took, and settles it (no
    // range blocks the call).  Complexity: O(ranges).
    void take_back_tickets_(std::uint32_t caller, FrameDepth depth, PostedTickets const& posted,
                            CallSlot& slot) const noexcept {
        for (PostedTicket const& ticket : posted) {
            if (mailbox_(ticket.member).try_take_back(Ticket::of(caller, depth.raw(), ticket.range))) {
                static_cast<void>(slot.settle(1));
            }
        }
    }

    // A member that took a ticket runs the job of its call, then settles the
    // ticket.  The member that settles the last part wakes the caller (the
    // life of a call).  A worker clears its mark before it settles, so the next
    // call of the caller finds the marks of the workers of this call clear.
    void run_ticket_(Worker& self, Ticket ticket) const noexcept {
        std::uint32_t const caller = ticket.caller();
        CallSlot& slot =
            call_slot_(caller, FrameDepth::check(ticket.depth()).expect("a ticket names a depth of the deque"));
        CallArg arg{.worker = self, .range = ticket.range()};
        ::foundation::os::run_in_fp_control(
            slot.control(), [](CallSlot const& call, CallArg& range) noexcept { call.run(range); }, slot, arg);
        end_run_(self);
        if (slot.settle(1)) {
            self.left_ticket_ = ::foundation::core::none;
            roster_.wake_one(key_, RosterWorker{caller});
        } else {
            self.left_ticket_ = ::foundation::core::Option<Ticket>::some(ticket);
        }
    }

    // True while a member runs the call of the ticket that another member left (the
    // stay of a member), and false for no ticket.  The slot is a part of the pool,
    // so the read is safe after the call ended.  A later call of the same slot
    // counts as the one of the ticket, and the bound of the stay holds for the two
    // together.
    [[nodiscard]] bool runs_call_of_(::foundation::core::Option<Ticket> const& left) const noexcept {
        for (Ticket const& ticket : left) {
            FrameDepth const depth = FrameDepth::check(ticket.depth()).expect("a ticket names a depth of the deque");
            return !call_slot_(ticket.caller(), depth).is_settled();
        }
        return false;
    }

    // A ticket of the mailbox of the member first, then a job of a victim,
    // then, with the wide reach, a ticket of the mailbox of another worker, or
    // no value (the tickets of others).  The own reach looks only at the mailbox
    // of the member.  Each search of a member for work of the pool ends in this
    // one.
    [[nodiscard]] ::foundation::core::Option<HelpStep> find_any_help_(std::uint32_t member,
                                                                      SearchReach reach) const noexcept {
        using Answer = ::foundation::core::Option<HelpStep>;
        ::foundation::core::Option<Ticket> ticket = take_ticket_(member);
        if (ticket.is_none() && reach != SearchReach::own) {
            ::foundation::core::Option<StolenJob> job = search_jobs_(member);
            if (job.is_some()) return Answer::some(HelpStep{std::move(job).expect("a job of a victim")});
            if (reach == SearchReach::wide) ticket = take_other_ticket_(member);
        }
        return std::move(ticket).match([](Ticket found) noexcept { return Answer::some(HelpStep{found}); },
                                       []() noexcept { return Answer{}; });
    }

    void run_help_(Worker& self, HelpStep step) const noexcept {
        std::move(step).match([this, &self](StolenJob job) noexcept { run_stolen_(self, job); },
                              [this, &self](Ticket ticket) noexcept { run_ticket_(self, ticket); });
    }

    // The wait of a caller of a call: it runs the help that find_any_help_
    // gives until each part of the call settled, and it spins for kPeerSpin
    // between two steps of help.  When the budget passes with no help, it
    // searches and parks through the roster as a joiner does, and the member
    // that settles the last part wakes its slot.
    void wait_call_(Worker& self, CallSlot const& slot) const noexcept {
        ::foundation::os::SpinArm const arm = ::foundation::os::spin_choice_of_process().plain;
        ::fixy::time::SpinDeadline deadline = ::fixy::time::SpinDeadline::after(nondet_, kPeerSpin);
        while (!slot.is_settled()) {
            ::foundation::core::Option<HelpStep> help = find_any_help_(self.index_, SearchReach::near);
            if (help.is_some()) {
                run_help_(self, std::move(help).expect("help for the caller of a call"));
                deadline = ::fixy::time::SpinDeadline::after(nondet_, kPeerSpin);
            } else if (deadline.has_passed(nondet_)) {
                park_call_(self, slot);
                return;
            } else {
                ::foundation::os::spin_turn(arm);
            }
        }
    }

    // The wait of a member in the roster: it runs the help that
    // find_help(reach) gives until has_ended() holds, and it parks through the
    // roster while a search finds neither.  The two calls read only the index
    // of the member, so the seat of the member is the one object of the member
    // that the call of the roster takes.  After a wide search it looks for a
    // ticket that it leaves, before it runs its help, which can take long.  A
    // search of the own reach comes after a wide one that found nothing, and it
    // sees no ticket of another mailbox, so the look follows it too.
    // next_stay(self) gives the reason of the member to stay awake in its next search
    // (the stay of a member), or NoStay.
    template <class HasEnded, class FindHelp, class NextStay>
    void help_until_(Worker& self, HasEnded const& has_ended, FindHelp const& find_help,
                     NextStay const& next_stay) const noexcept {
        SearchReach last_reach = SearchReach::near;
        auto const search = [&has_ended, &find_help, &last_reach](SearchReach reach) noexcept {
            using Answer = ::foundation::core::Option<WaitStep>;
            last_reach = reach;
            if (::foundation::linear::call_lent(has_ended)) return Answer::some(WaitStep{WaitEnd{}});
            return ::foundation::linear::call_lent(find_help, reach)
                .match([](HelpStep help) noexcept { return Answer::some(WaitStep{std::move(help)}); },
                       []() noexcept { return Answer{}; });
        };
        bool is_waiting = true;
        while (is_waiting) {
            auto const stay = ::foundation::linear::call_lent(next_stay, self);
            WaitStep step = self.seat_.template find_work<detail::UnaskedSearch>(key_, alloc_, search, stay)
                                .expect("a search of a member gives a value");
            if (last_reach != SearchReach::near) wake_for_a_left_ticket_(self.index_);
            roster_.wake_for_left_jobs(
                key_, RosterWorker{self.index_},
                [this, index = self.index_](std::uint32_t most) noexcept { return count_held_deques_(index, most); });
            is_waiting = std::move(step).match(
                [this, &self](HelpStep help) noexcept {
                    start_run_(self);
                    run_help_(self, std::move(help));
                    return true;
                },
                [](WaitEnd) noexcept { return false; });
        }
    }

    // The park of a caller of a call: it helps through the roster until each
    // part of the call settled.
    void park_call_(Worker& self, CallSlot const& slot) const noexcept {
        help_until_(
            self, [&slot]() noexcept { return slot.is_settled(); },
            [this, index = self.index_](SearchReach reach) noexcept { return find_any_help_(index, reach); },
            [](Worker& /*self*/) noexcept { return detail::NoStay{}; });
    }

    // The stealer end of each deque of a worker and of a caller slot, before
    // any worker starts.
    [[nodiscard]] ::foundation::core::FixedList<typename Deque::StealerEnd, kMembers>
    stealers_of_(std::size_t members) noexcept {
        ::foundation::core::FixedList<typename Deque::StealerEnd, kMembers> stealers{};
        for (std::uint32_t index = 0; index < members; ++index) {
            static_cast<void>(
                stealers.append(mint_chase_lev_stealer(deque_(index))).expect("a pool has at most kMembers deques"));
        }
        return stealers;
    }

    // Runs body(worker), and gives its value, or Unit for a body that gives nothing.
    template <class Body>
    [[nodiscard]] static ::foundation::core::body_value_t<::foundation::linear::lent_result_t<Body&, Worker&>>
    value_of_run_(Body& body, Worker& self) noexcept {
        if constexpr (std::is_void_v<::foundation::linear::lent_result_t<Body&, Worker&>>) {
            ::foundation::linear::call_lent(body, self);
            return ::foundation::core::Unit{};
        } else {
            return ::foundation::linear::call_lent(body, self);
        }
    }

    // Runs body(worker) as the worker of the index on the calling thread.  The
    // release of the owner end and of the seat gives the claims of the deque
    // and of the slot of the roster back, so the next caller of a slot takes
    // them again.  At the end of the batch of jobs of the call, the caller
    // posts the envelopes that the jobs it ran left open in the outbox of its
    // heap (foundation/alloc/Outbox.h), as each park of its seat does.  A
    // steal posts none: the flush is a call into the allocator, which the hot
    // path of a steal does not take.
    template <class Body>
    [[nodiscard]] auto run_as_member_(std::uint32_t index, Body& body) const noexcept {
        auto ends = mint_chase_lev_ends(deque_(index));
        Seat seat = roster_.claim_seat(RosterWorker{index});
        Worker self{*this, nondet_, index, ends.owner, seat};
        // Worker 0 runs the body and not the loop, so its mark stays set.
        start_run_(self);
        auto result = value_of_run_(body, self);
        std::move(seat).release();
        std::move(ends.owner).release();
        ::foundation::alloc::OutboxFlushed const flushed = ::foundation::alloc::flush_thread_outbox(alloc_);
        static_cast<void>(flushed);
        return result;
    }

    // Runs body(worker) alone on the calling thread (the caller slots).  The
    // worker has a private deque, which no thief reads, and it starts at the
    // depth of the deque, so each join and each split runs inline and the
    // worker never publishes a job or waits.  Its index names no member of
    // the pool, and its seat is empty: each door of it ends the process.
    template <class Body>
    [[nodiscard]] auto run_alone_(Body& body) const noexcept {
        Deque alone{};
        auto ends = mint_chase_lev_ends(alone);
        Seat seat = roster_.make_empty_seat();
        Worker self{*this, nondet_, kAlone, ends.owner, seat};
        self.depth_ = static_cast<std::uint32_t>(kDepth);
        auto result = value_of_run_(body, self);
        ::foundation::linear::drop(std::move(seat));
        ::foundation::linear::drop(std::move(ends.owner));
        return result;
    }

    // The index of a worker that runs alone.
    static constexpr std::uint32_t kAlone = ~std::uint32_t{0} - 1;

    // The caller slots as keys of the set of the claims.  A pool of no caller
    // slot keeps a set of one key, which no visitor claims, because
    // serve_visitor refuses such a pool.
    static constexpr std::size_t kSlotCount = MaxCallers == 0 ? 1 : MaxCallers;
    using CallerSlot = ::foundation::core::Index<kSlotCount>;

    // The loop of a worker: it helps through the roster until the stop, and it stays while
    // the call that it left still runs (the stay of a member).
    void serve_(Worker& self) const noexcept {
        help_until_(
            self, [this]() noexcept { return stop_mark_.get() != 0; },
            [this, index = self.index_](SearchReach reach) noexcept { return find_any_help_(index, reach); },
            [this](Worker& member) noexcept {
                return [this, left = member.left_ticket_.take()]() noexcept { return runs_call_of_(left); };
            });
    }

    // One search of the member of the index for a job of a victim, or no
    // value (the plan).  The walk of the plan names no caller slot, and the
    // walk of the slots skips the slot of the searcher.  Complexity: linear in
    // the workers and the caller slots, with no allocation.
    [[nodiscard]] ::foundation::core::Option<StolenJob> search_jobs_(std::uint32_t searcher) const noexcept {
        using ::fixy::topology::StealStep;
        ::foundation::core::Option<StolenJob> found{};
        plan_.visit_victims(
            ::foundation::core::Option<RosterWorker>::some(RosterWorker{searcher}),
            [this, &found](VictimWorker victim) noexcept { return steal_step_(victim.worker.raw(), found); });
        if (MaxCallers == 0 || found.is_some()) return found;
        ::foundation::core::BitSet<kSlotCount> const claimed = claimed_slots_.snapshot();
        claimed.with_keys([this, searcher, &found](auto const& slots) noexcept {
            for (CallerSlot const slot : slots) {
                std::uint32_t const victim = workers_ + static_cast<std::uint32_t>(slot.raw());
                if (victim == searcher) continue;
                StealStep step = steal_step_(victim, found);
                if (step == StealStep::retry) step = steal_step_(victim, found);
                if (step == StealStep::stop) break;
            }
        });
        return found;
    }

    // The count of the deques that hold a job, at most most of them (the end of
    // a search of fixy/concurrent/SleepRoster.h).  The look goes from the
    // worker after the member on, so it reads the deques of its own group
    // first, and then the claimed caller slots.  The caller ran the fence of
    // the end of a search, so the look sees each job whose post counted on a
    // searcher.  An owner or a thief can empty a deque after the read, and then
    // a woken worker finds nothing and sleeps again.  Complexity: two loads for
    // each worker and for each claimed caller slot, until the count is most.
    //
    // When no job waits, the look reads each deque.  At 224 deques the median
    // of one look is 0.33 us when no owner changes a deque, and 5.0 us when
    // other cores change each deque without a stop.  A futex wake that finds
    // nothing costs its caller some microseconds too.  These are the times of
    // 224 deques and not of 224 running workers: 12 cores measured them.
    [[nodiscard]] std::uint32_t count_held_deques_(std::uint32_t member, std::uint32_t most) const noexcept {
        std::uint32_t held = 0;
        auto const look = [this, &held](std::uint32_t other) noexcept {
            auto const& stealer = *stealers_.get(other).expect("a worker of the pool has a stealer end");
            if (!stealer.empty_approx(nondet_)) ++held;
        };
        for (std::uint32_t step = 1; step <= workers_ && held < most; ++step) {
            look((member + step) % workers_);
        }
        if (MaxCallers == 0 || held >= most) return held;
        ::foundation::core::BitSet<kSlotCount> const claimed = claimed_slots_.snapshot();
        claimed.with_keys([this, &look, &held, most](auto const& slots) noexcept {
            for (CallerSlot const slot : slots) {
                if (held >= most) break;
                look(workers_ + static_cast<std::uint32_t>(slot.raw()));
            }
        });
        return held;
    }

    // One steal from a victim, as a step of a walk: stop when the steal took
    // the oldest job of the victim, which it writes in found, retry after a
    // lost race, and next for an empty deque.
    [[nodiscard]] ::fixy::topology::StealStep steal_step_(std::uint32_t victim,
                                                          ::foundation::core::Option<StolenJob>& found) const noexcept {
        using ::fixy::topology::StealStep;
        return (*stealers_.get(victim).expect("a worker of the pool has a stealer end"))
            .steal_top()
            .match(
                [victim, &found](TaskIndex depth) noexcept {
                    // A deque holds only the depths that a join of its owner
                    // pushed, each below the depth of the deque.
                    found = ::foundation::core::Option<StolenJob>::some(
                        StolenJob{.victim = victim,
                                  .depth = FrameDepth::check(static_cast<std::size_t>(depth))
                                               .expect("a stolen depth lies below the depth of the deque")});
                    return StealStep::stop;
                },
                [](StealEmpty) noexcept { return StealStep::next; },
                [](StealRetry) noexcept { return StealStep::retry; });
    }

    // Runs the job of a frame that a steal took, then opens the latch of the
    // frame.  The joiner can put its next job in the frame after the open, so
    // the thief reads nothing of the frame after it.  A joiner that marked the
    // latch parked waits in the roster, so the thief wakes its slot (the wait
    // of a joiner).
    void run_stolen_(Worker& self, StolenJob job) const noexcept {
        steals_.add(1);
        ::foundation::SoleWriterProof<WorkerPool, FrameThief> const proof{};
        typename JobFrame::ThiefKey const key{proof};
        JobFrame& frame = frame_(job.victim, job.depth);
        bool has_parked_joiner = false;
        ::foundation::os::run_in_fp_control(
            frame.control(key),
            [](JobFrame& stolen, typename JobFrame::ThiefKey const& thief_key, Worker& thief,
               bool& has_parked) noexcept { has_parked = stolen.run_stolen(thief_key, thief, thief.index_); },
            frame, key, self, has_parked_joiner);
        end_run_(self);
        if (has_parked_joiner) roster_.wake_one(key_, RosterWorker{job.victim});
    }

    // The help for the joiner of the index while a thief runs its b: a job of
    // the thief first, then the help that each member finds (the join).  The
    // own reach looks at no deque.  The search reads no stop: a joiner waits
    // for its b also when the pool stops.
    [[nodiscard]] ::foundation::core::Option<HelpStep> find_help_(std::uint32_t joiner, JobFrame const& frame,
                                                                  SearchReach reach) const noexcept {
        if (reach == SearchReach::own) return find_any_help_(joiner, reach);
        ::foundation::core::Option<StolenJob> from_thief{};
        for (std::uint32_t const thief : frame.thief()) {
            static_cast<void>(steal_step_(thief, from_thief));
        }
        return std::move(from_thief)
            .match([](StolenJob job) noexcept { return ::foundation::core::Option<HelpStep>::some(HelpStep{job}); },
                   [this, joiner, reach]() noexcept { return find_any_help_(joiner, reach); });
    }

    // The spin of a joiner (the wait of a joiner): it runs the help that
    // find_help_ gives until the latch opens, and it spins for kPeerSpin
    // between two steps of help.  True when the latch opened, and false when
    // the budget passed with no help.
    [[nodiscard]] bool spin_while_helping_(Worker& self, JobFrame const& frame,
                                           typename JobFrame::WaitKey const& key) const noexcept {
        ::foundation::os::SpinArm const arm = ::foundation::os::spin_choice_of_process().plain;
        ::fixy::time::SpinDeadline deadline = ::fixy::time::SpinDeadline::after(nondet_, kPeerSpin);
        while (!frame.is_open(key)) {
            ::foundation::core::Option<HelpStep> help = find_help_(self.index_, frame, SearchReach::near);
            if (help.is_some()) {
                run_help_(self, std::move(help).expect("help for the joiner"));
                deadline = ::fixy::time::SpinDeadline::after(nondet_, kPeerSpin);
            } else if (deadline.has_passed(nondet_)) {
                return false;
            } else {
                ::foundation::os::spin_turn(arm);
            }
        }
        return true;
    }

    // The park of a joiner that marked its latch parked (the wait of a
    // joiner): it helps through the roster until the latch opens.  A post of
    // new work wakes it to help, and the thief wakes its slot after the open.
    void wait_in_roster_(Worker& self, JobFrame const& frame, typename JobFrame::WaitKey const& key) const noexcept {
        help_until_(
            self, [&frame, &key]() noexcept { return frame.is_open(key); },
            [this, index = self.index_, &frame](SearchReach reach) noexcept { return find_help_(index, frame, reach); },
            [](Worker& /*self*/) noexcept { return detail::NoStay{}; });
    }

    // The roster of the members (the wait of a joiner): the place of each
    // worker of the plan, then a group and a node of its own for each caller
    // slot, after those of the plan.  So a post near a worker wakes a worker
    // first, and a parked caller only when no worker sleeps.  The budget is the
    // one of the spin before a park.  Complexity: linear in the members.
    [[nodiscard]] static SleepRoster<kMembers> roster_of_(WorkerPlan<MaxWorkers> const& plan,
                                                          ::foundation::os::WaitBudget budget,
                                                          ::foundation::os::WaitBudget stay) noexcept {
        ::foundation::core::FixedList<WorkerPlace, kMembers> places{};
        std::uint32_t groups = 0;
        std::uint32_t nodes = 0;
        for (WorkerPlace const place : plan.places()) {
            static_cast<void>(places.append(place).expect("a plan holds at most MaxWorkers workers"));
            groups = ::foundation::core::max(groups, std::uint32_t{place.group.raw()} + 1);
            nodes = ::foundation::core::max(nodes, std::uint32_t{place.node.raw()} + 1);
        }
        for (std::uint32_t slot = 0; slot < MaxCallers; ++slot) {
            WorkerPlace const caller{
                .group = PlaceGroup{::foundation::core::narrow<std::uint16_t>(groups + slot).expect("a group of 1023")},
                .node = PlaceNode{::foundation::core::narrow<std::uint16_t>(nodes + slot).expect("a node of 1023")}};
            static_cast<void>(places.append(caller).expect("a pool holds MaxCallers caller slots"));
        }
        return SleepRoster<kMembers>{places.view(), budget, stay};
    }

    // The budget of a stay of a member of the plan: the time of PeerSpin when each member
    // has a CPU (stay_budget_of), and zero for a pool whose workers do not spin.
    template <class Ctx>
    [[nodiscard]] static ::foundation::os::WaitBudget
    stay_budget_of_(Ctx const& ctx, WorkerPlan<MaxWorkers> const& plan, MemberCpus cpus) noexcept {
        if (plan.count() > kMostSpinningWorkers) return ::foundation::os::WaitBudget::zero();
        return detail::stay_budget_of(
            ::foundation::effects::extract_bare_from_ctx<::foundation::effects::Effect::Nondet>(ctx), cpus,
            PeerSpin::time);
    }

    // The budget of the spin of a worker of the plan before its park (the spin
    // of fixy/concurrent/SleepRoster.h): the wait budget of the process, and no
    // spin for more than kMostSpinningWorkers workers.  The start of a pool
    // measures no wake cost, because its caller waits for it.  In a process with
    // no measured one, a worker with a CPU of its own spins for kShortSpin, about
    // the cost of one park and its wake.  A worker that shares its CPU spins for
    // the shorter default, because another member can need that CPU.  The spin is
    // at most that of a joiner, so a measure on a host that wakes its threads
    // late gives no long spin.
    template <class Ctx>
    [[nodiscard]] static ::foundation::os::WaitBudget
    park_budget_of_(Ctx const& ctx, WorkerPlan<MaxWorkers> const& plan, MemberCpus cpus) noexcept {
        if (plan.count() > kMostSpinningWorkers) return ::foundation::os::WaitBudget::zero();
        using ::foundation::os::WaitNanoseconds;
        WaitNanoseconds const unknown_wake =
            cpus == MemberCpus::one_each ? WaitNanoseconds{std::uint64_t{::foundation::os::kShortSpin.nanoseconds}}
                                         : ::foundation::os::kDefaultWakeNanos;
        return ::fixy::time::wait_budget_capped_at(
            ::foundation::effects::extract_bare_from_ctx<::foundation::effects::Effect::Nondet>(ctx), kPeerSpin,
            unknown_wake);
    }

    // The plan of the workers, which only the constructor writes (the plan).
    WorkerPlan<MaxWorkers> const plan_;
    mutable SleepRoster<kMembers> roster_;
    mutable ::foundation::core::SharedRow<Deque, kMembers> deques_{};
    mutable ::foundation::core::SharedRow<JobFrame, kMembers * kDepth> frames_{};
    // The slot of the call of each depth of each member, and the mailbox of
    // each worker (the grains).
    mutable ::foundation::core::SharedRow<CallSlot, kMembers * kDepth> call_slots_{};
    mutable ::foundation::core::SharedRow<Mailbox, MaxWorkers> mailboxes_{};
    ::foundation::core::FixedList<typename Deque::StealerEnd, kMembers> const stealers_;
    // The parts that only the constructor writes, before the lines of the
    // counters, so a write of a counter or of a claim moves no line that a
    // search or a post reads them from.
    ::fixy::futex::FutexKey const key_;
    ::foundation::effects::cap::Nondet const nondet_;
    ::foundation::effects::cap::Alloc const alloc_;
    std::uint32_t const workers_ = 0;
    // Whether each member has a CPU of its own (wake_for_a_left_ticket_), and
    // the bytes after it.
    MemberCpus const cpus_ = MemberCpus::shared;
    ::foundation::core::FixedArray<std::uint8_t, 3> const cpus_pad_{};
    // The steals, one shard for each thread (foundation/Sharded.h), so a
    // steal takes no line that another thief writes.  The member needs no
    // line of its own: it holds only the offset of the shards in the slot
    // block of each thread, which no thread writes after the construction.
    ::foundation::ShardedTally const steals_{};
    // 0 until the first stop, then 1 for good: the mark only moves forward,
    // so no write ends a stop.  The mark holds a cache line of its own.
    mutable ::fixy::AtomicMonotonic<std::uint64_t> stop_mark_ = ::fixy::mint_atomic_monotonic<std::uint64_t>(0);
    // The set holds slot s while a caller holds caller slot s (the caller
    // slots).  A claim acquires the free of the last caller of the slot.
    alignas(64) mutable ::foundation::core::AtomicBitSet<kSlotCount> claimed_slots_{};
};

namespace detail {

// The scoped run of run_worker_pool, the one owner of a pool other than
// PoolHost (the doors of the pool).  It is the friend of PoolKey, so it holds
// static members only.
struct ScopedPoolRun final : ::foundation::NoObject<ScopedPoolRun> {
    // The pool lives in a Box that the frame of the call owns, and the call
    // joins each worker before it returns.  A pool holds the deque and the
    // frames of each member, some MiB at the most workers, so it does not
    // stand on the stack of the caller.
    template <std::size_t MaxWorkers, class Ctx, class Body>
    [[nodiscard]] static auto run(Ctx const& ctx, ::fixy::thread::ThreadOptions const& options,
                                  WorkerPlan<MaxWorkers> const& plan, Body& body) noexcept {
        ::foundation::core::Box<WorkerPool<MaxWorkers, 0>> const owned =
            ::foundation::core::mint_box<WorkerPool<MaxWorkers, 0>>(
                ::foundation::effects::extract_bare_from_ctx<::foundation::effects::Effect::Alloc>(ctx),
                PoolKey<MaxWorkers, 0>{}, ctx, plan, member_cpus_of(options.affinity, plan.count()));
        WorkerPool<MaxWorkers, 0> const& pool = *owned;
        auto const worker = [&pool](::fixy::thread::BesideIndex index) noexcept { pool.serve_worker(index.raw() + 1); };
        auto const caller = [&pool, &body]() noexcept { return pool.serve_caller(body); };
        return ::fixy::thread::run_beside_each(
            ctx, options,
            ::fixy::thread::BesideCount<MaxWorkers>::check(plan.count() - 1).expect("a plan holds at most MaxWorkers"),
            worker, caller);
    }
};

}  // namespace detail

// Runs body(caller) with a pool of the workers of the plan, the caller as
// worker 0, and gives the value of the body (the workers).  The workers start
// one time with the options, and the call joins them before it returns (the
// plan).  Complexity: one start and one join for each worker after the first.
// The pool of the call holds no caller slot: the caller is worker 0.
//
// The door lends the body to the continuation of run_beside_each by reference,
// so the store gate of that door reads the captures of the body (the stores of
// a body of fixy/os/ThreadTasks.h).  A body that a const call runs goes in as a
// const object.  No call then writes a View that it holds by value, so the gate
// admits such a View.  The gate cannot read behind a CallRef, so the door refuses
// one (rule 12 of foundation/Closure.h).  A refused body reaches no second gate, so
// it gives that one error.
template <std::size_t MaxWorkers, class Ctx, class Body>
    requires CtxRunsWorkerPool<Ctx> && PoolRunBody<std::remove_reference_t<Body>, PoolWorker<MaxWorkers, 0>>
[[nodiscard]] auto run_worker_pool(Ctx const& ctx, ::fixy::thread::ThreadOptions const& options,
                                   WorkerPlan<MaxWorkers> const& plan, Body&& body) noexcept {
    ::foundation::linear::lend_kept(body);
    constexpr bool hides_captures = ::foundation::closure::holds_erased_call(^^Body);
    static_assert(!hides_captures,
                  "run_worker_pool: the body is a CallRef or holds one.  A CallRef hides the captures of its callable, "
                  "so the check cannot read which borrows it keeps.  Give the door the callable itself");
    if constexpr (hides_captures) {
        return ::foundation::core::Unit{};
    } else if constexpr (PoolRunBody<std::remove_reference_t<Body> const, PoolWorker<MaxWorkers, 0>>) {
        return detail::ScopedPoolRun::run<MaxWorkers>(ctx, options, plan, std::as_const(body));
    } else {
        return detail::ScopedPoolRun::run<MaxWorkers>(ctx, options, plan, body);
    }
}

}  // namespace fixy::concurrent
