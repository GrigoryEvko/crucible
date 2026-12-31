#pragma once

// A pool of workers that start one time and serve each caller until the pool
// ends: the long-lived form of the pool of fixy/concurrent/WorkerPool.h.
//
//   mint_pool_host<MaxWorkers, MaxCallers>(ctx, options, plan)
//                       starts one seat for each worker of the plan, and
//                       gives the Box of the host, or a RefusedSeats when a
//                       seat did not start
//   host.run(ctx, body) runs body(worker) on the calling thread as the worker
//                       of a caller slot, and gives the value of the body
//   the end of the host stops each worker and joins it
//
// Seats
//   Each worker is a WorkerSeat, an owner with one OwnerThread of
//   fixy/os/OwnedThread.h as its last member.  The seat holds a Ref of the
//   pool of its host, which only WorkerPoolRefDoor lends, and only to the
//   host.  The thread of a seat serves the pool until the pool stops: it
//   steals, runs the stolen halves, and parks through the SleepRoster.  The
//   seats are the last part of the host, so they stop and join before the
//   pool ends: the end of a seat calls the stop of the pool and joins its
//   thread.  The check file of this header reads that order from the class
//   with check_end_order of foundation/core/EndOrder.h, so a move of a member
//   breaks the build.  The host is Pinned and lives in a Box, so each seat and
//   each reference of a thread to the pool keep one address.
//
// Callers
//   A caller is a temporary worker of the pool (the caller slots of
//   WorkerPool.h).  It claims a caller slot, runs its body on its own thread,
//   and publishes the halves of its joins on the deque of the slot, where the
//   seats steal them.  No queue hands the call to a seat, for two reasons:
//     - The body starts at once on the calling thread, with no handoff and no
//       wake before its first grain, and the caller helps while it waits.
//     - A call from inside a body that a seat runs cannot deadlock.  Each
//       waiter steals, so no state has each worker parked on a job that no
//       free worker takes.  A queue of jobs with a parked caller has that
//       deadlock, unless the pool knows its own threads through state of the
//       thread, which the base refuses.
//   The claimed slots are the keys of an AtomicBitSet of the pool.  A caller
//   that finds each slot claimed runs its body alone on its own thread, with
//   each join and each split inline: no wait, the same bits of a reduce, and
//   no parallelism.  A wait for a free slot could deadlock, as WorkerPool.h
//   says.
//
// Nested work
//   A body of a grain takes the worker that runs the grain
//   (worker.for_each_grain of WorkerPool.h).  A grain with parallel work of
//   its own runs it on that worker, through its join and its loops: the work
//   stays on the deques of the pool, with full parallelism, and claims no
//   slot.  host.run from inside a grain is the slow route.  It claims a
//   second slot, and when each slot is claimed it runs alone.
//
// Places of the seats
//   The pool holds the WorkerPlan of the host (fixy/concurrent/WorkerPlan.h),
//   and seat k is worker k of the plan.  Each seat starts its thread in a
//   call of its own, with the options of seat_options.  A seat of a HostPlan takes the
//   mask of the plan near its CPU, in general its L3 group (the masks of WorkerPlan.h).
//   Only the start of the seats reads the masks, so the host does not keep them.  A
//   group has a core for each of its seats, and they sit next to each other in
//   the steal order.  So Linux keeps the seats apart, and it can move a seat away
//   from a core that a thread of another program takes.  A seat on an isolated
//   CPU takes that CPU alone.  A seat with no CPU in the plan, such
//   as a seat of a flat plan, takes the CPU k of the mask under OneCpuEach,
//   modulo the count of the CPUs of the mask, as the thread door gives the
//   thread k of one call.  The thread door would give each seat the first
//   CPU of the mask, because each seat is a call of its own.
//
// Fork
//   A child of fork() holds only the thread that called fork, and a copy of
//   the host whose seats run only in the parent.  So the mint arms the epoch
//   of a fork (foundation/os/Fork.h), and the host keeps the epoch of its
//   mint.  In a process of another epoch the host sees no seat:
//     - A run runs alone on the calling thread, as a caller that finds each
//       slot claimed does.  It claims no slot and posts no job, so no half of
//       the child waits for a seat that the child lacks, and the child never
//       steals a half that a thread of the parent published before the fork.
//       A reduce gives the same bits, because the bits come only from the
//       plan.
//     - workers() gives 0.
//     - The end of the host joins no seat: the OwnerThread of each seat runs
//       no stop and no join in a child (fixy/os/OwnedThread.h).  The frames
//       of the seats leak in the child, by intent.
//
// Stages of a pipeline
//   A stage of fixy/concurrent/Pipeline.h loops for the life of its pipeline
//   and parks on its channels, and stages wait on each other.  On a seat such
//   a stage would hold that worker for its whole life, and stages that wait
//   on each other each need a thread of their own.  So a stage keeps its own
//   thread, and a stage that has parallel work runs it through host.run.
//
// Gate
//   The mint starts threads, takes heap storage for the host and the frames
//   of the threads, may use the futex, and owns Nondet for the spins
//   (CtxRunsWorkerPool of WorkerPool.h).  A run parks on its slot of the
//   roster while it waits for a join, so it takes a context that owns Block
//   (CtxVisitsPool), and the park calls the futex with the key of the pool,
//   which the context of the mint granted.  It takes no Nondet: the result
//   of a run is fixed by the plan and the fixed tree, so the race of the
//   steals stays inside the pool, under the tag of Nondet of the mint (the
//   gate of WorkerPool.h).  A body of a run runs on the calling thread, and
//   the halves of its joins pass the closure check of the joins of
//   WorkerPool.h.

#include <fixy/concurrent/WorkerPlan.h>
#include <fixy/concurrent/WorkerPool.h>
#include <fixy/os/OwnedThread.h>
#include <fixy/os/ThreadTasks.h>
#include <foundation/ByteSeal.h>
#include <foundation/Closure.h>
#include <foundation/Linear.h>
#include <foundation/NoObject.h>
#include <foundation/Pinned.h>
#include <foundation/Platform.h>
#include <foundation/Transfer.h>
#include <foundation/algebra/lattices/AffinityLattice.h>
#include <foundation/core/Atomic.h>
#include <foundation/core/Choice.h>
#include <foundation/core/Fatal.h>
#include <foundation/core/Ref.h>
#include <foundation/core/Region.h>
#include <foundation/effects/Ctx.h>
#include <foundation/effects/Effect.h>
#include <foundation/os/Errno.h>
#include <foundation/os/Fork.h>

#include <concepts>
#include <cstddef>
#include <cstdint>
#include <type_traits>
#include <utility>

namespace fixy::concurrent {

template <std::size_t MaxWorkers, std::size_t MaxCallers>
class PoolHost;

}  // namespace fixy::concurrent

namespace foundation::core {

// The door of a PoolHost to the door of a Ref (the seats).  Its one member is
// private, and PoolHost is its one friend.  The invariant: the host lends its
// pool only to the seats that it holds, and the seats end before the pool,
// so no Ref of the pool outlives it.  A home owner row of
// utils/rule-table.txt keeps this definition in this header.
class WorkerPoolRefDoor final : ::foundation::NoObject<WorkerPoolRefDoor> {
    template <std::size_t MaxWorkers, std::size_t MaxCallers>
    friend class ::fixy::concurrent::PoolHost;

    // The pool of a host, as a Ref of the brand of its seats.
    template <::foundation::brand::IsBrand Brand, RefTarget T>
    [[nodiscard]] CRUCIBLE_INLINE static constexpr Ref<T, Brand> lend_(T& object) noexcept {
        return detail::RefDoor::lend<Brand>(object);
    }
};

}  // namespace foundation::core

namespace fixy::concurrent {

// The options of the thread of seat k of a plan with no CPU (the places of the
// seats).  Under OneCpuEach, it takes the CPU k of the mask of the options, modulo the
// count of its CPUs.  Each other option stays as it is, and so do the options under
// SharedMask or with an empty mask.  Complexity: linear in the CPUs of the mask.
template <std::size_t MaxWorkers>
[[nodiscard]] ::fixy::thread::ThreadOptions seat_options(WorkerPlan<MaxWorkers> const& /*plan*/,
                                                         ::fixy::thread::ThreadOptions const& options,
                                                         std::uint32_t seat) noexcept {
    ::fixy::thread::ThreadOptions one = options;
    one.placement = ::fixy::thread::ThreadPlacement::SharedMask;
    std::uint16_t const count = options.affinity.popcount();
    if (options.placement != ::fixy::thread::ThreadPlacement::OneCpuEach || count == 0) return options;
    std::uint32_t const position = seat % count;
    std::uint32_t at = 0;
    for (::foundation::algebra::lattices::CpuIndex const cpu : options.affinity) {
        if (at == position) {
            one.affinity = ::foundation::algebra::lattices::mask_of_cpu(cpu).expect("a CPU of a mask has a mask");
            return one;
        }
        ++at;
    }
    ::foundation::core::unreachable();
}

// The options of the thread of seat k of a plan of a host: the mask of worker k of the
// plan.  A worker with no CPU takes the options as a seat of the form above.  Complexity:
// linear in the CPUs of the mask.
template <std::size_t MaxWorkers>
[[nodiscard]] ::fixy::thread::ThreadOptions seat_options(HostPlan<MaxWorkers> const& plan,
                                                         ::fixy::thread::ThreadOptions const& options,
                                                         std::uint32_t seat) noexcept {
    for (::foundation::algebra::lattices::AffinityMask const& mask : plan.mask_of(RosterWorker{seat})) {
        ::fixy::thread::ThreadOptions one = options;
        one.placement = ::fixy::thread::ThreadPlacement::SharedMask;
        one.affinity = mask;
        return one;
    }
    return seat_options(plan.workers, options, seat);
}

// A context that starts a host of a plan: a flat plan of at most MaxWorkers workers, or a
// plan of the cores of a host.
template <class Ctx, class Plan, std::size_t MaxWorkers>
concept CtxStartsPoolHost =
    CtxRunsWorkerPool<Ctx> && (std::same_as<Plan, WorkerPlan<MaxWorkers>> || std::same_as<Plan, HostPlan<MaxWorkers>>);

// The brand of the Ref of the pool that each seat of a pool of the type Pool
// holds.
template <class Pool>
struct SeatBrand final {};

// The key of the constructor of a seat: only the host builds one.
template <std::size_t MaxWorkers, std::size_t MaxCallers>
class SeatKey final {
    friend class PoolHost<MaxWorkers, MaxCallers>;
    constexpr SeatKey() noexcept = default;

    [[no_unique_address]] ::foundation::lifetime::byte_seal seal_{};
};

// The seat of one worker of a host (the seats).  The thread of the seat
// writes only parts that two threads can write: the pool, through its const
// doors, and the word of a refused start, an Atomic.  So the seat states
// synchronized{} (foundation/Transfer.h).
template <std::size_t MaxWorkers, std::size_t MaxCallers>
class[[= ::foundation::transfer::synchronized{}]] WorkerSeat
    : ::foundation::Pinned<WorkerSeat<MaxWorkers, MaxCallers>> {
public:
    using Pool = WorkerPool<MaxWorkers, MaxCallers>;
    using PoolRef = ::foundation::core::Ref<Pool const, SeatBrand<Pool>>;

    // Starts the thread of the seat when the index is below the count of the
    // workers of the plan, with the options.  A start that fails keeps its
    // error number in the seat, and the seat then holds no thread.
    template <class Ctx>
        requires CtxRunsWorkerPool<Ctx>
    WorkerSeat(SeatKey<MaxWorkers, MaxCallers> /*key*/, PoolRef pool, std::uint32_t index, Ctx const& ctx,
               ::fixy::thread::ThreadOptions const& options, std::size_t workers) noexcept
        : pool_{pool}, index_{index} {
        if (index_ >= workers) return;
        auto started = ::fixy::thread::mint_owner_thread<&WorkerSeat::thread_, &WorkerSeat::request_stop_>(
            ctx, options, *this, [](WorkerSeat& seat) noexcept { seat.serve_(); });
        if (started.is_err()) {
            refused_start_.store_release(
                static_cast<std::uint16_t>(std::move(started).err().expect("a refused start holds its error")));
        }
    }

    WorkerSeat(WorkerSeat const&) = delete("the thread of a seat borrows the seat at one address");
    WorkerSeat& operator=(WorkerSeat const&) = delete("the thread of a seat borrows the seat at one address");
    ~WorkerSeat() = default;

    // The error number of a refused start, or no value.
    [[nodiscard]] ::foundation::core::Option<::foundation::os::Errno> refused_start() const noexcept {
        std::uint16_t const code = refused_start_.load_acquire();
        if (code == 0) return ::foundation::core::none;
        return ::foundation::core::Option<::foundation::os::Errno>::some(::foundation::os::Errno{code});
    }

private:
    // The life of the thread: it serves the pool until the pool stops.
    void serve_() const noexcept { pool_->serve_worker(index_); }

    // The stop hook of the OwnerThread: it stops the pool and wakes each
    // worker, and the OwnerThread then joins.
    void request_stop_() noexcept { pool_->stop(); }

    PoolRef const pool_;
    std::uint32_t const index_ = 0;
    ::foundation::core::Atomic<std::uint16_t> refused_start_{0};
    ::fixy::thread::OwnerThread<WorkerSeat> thread_{};
};

// The error of mint_pool_host: the error number of the first seat that did
// not start, and the count of the seats that started.  The host ended, and
// it joined each seat that started.
struct RefusedSeats {
    ::foundation::os::Errno error{};
    std::uint32_t started = 0;
};

// The key of the constructor of a host: only mint_pool_host builds one.
template <std::size_t MaxWorkers, std::size_t MaxCallers>
class HostKey final {
    template <std::size_t Workers, std::size_t Callers, class Ctx, class Plan>
        requires CtxStartsPoolHost<Ctx, Plan, Workers>
    friend ::foundation::core::Result<::foundation::core::Box<PoolHost<Workers, Callers>>, RefusedSeats>
    mint_pool_host(Ctx const& ctx, ::fixy::thread::ThreadOptions const& options, Plan const& plan) noexcept;
    constexpr HostKey() noexcept = default;

    [[no_unique_address]] ::foundation::lifetime::byte_seal seal_{};
};

// The policy of the body of a run (foundation/Closure.h): the calling thread
// calls it one time, in a frame that ends before the call returns.
inline constexpr ::foundation::closure::DoorPolicy host_run_policy{
    .crossing = ::foundation::closure::Crossing::SameThread,
    .calls = ::foundation::closure::QttGrade::One,
    .stores = ::foundation::closure::BodyStores::Refused,
};

// The host (the seats, the callers).  Each door is const, and it writes only
// the pool, whose doors are const and synchronized, and the seats, whose
// threads only the constructor and the end of the host touch.  So the host
// states synchronized{}.  It also states lends_no_wait{}, so an independent part of a
// loop can run a loop of its own on it (rule 13 of foundation/Closure.h).  A caller runs
// alone when each slot is claimed, and it helps with the work that it waits for, so a
// run ends when that work ends.  Two halves of a join and two grains of a loop cannot
// wait for each other (the independent halves and the independent grains of
// fixy/concurrent/WorkerPool.h), so that work needs no second member.  The counts of
// the steals and of the wakes take the tag of Nondet, and each other read gives a fact of
// the mint.  A caller of run can sleep and can help with a job of another caller, as a
// worker does, so the host states parks_its_caller{} too: no body under a lock runs work
// on it.
template <std::size_t MaxWorkers, std::size_t MaxCallers>
class[[= ::foundation::transfer::synchronized{}]][[= ::foundation::transfer::lends_no_wait{}]]
     [[= ::foundation::transfer::parks_its_caller{}]] PoolHost
    : ::foundation::Pinned<PoolHost<MaxWorkers, MaxCallers>> {
    static_assert(MaxCallers >= 1, "a host serves its callers through caller slots, so it holds one");

public:
    using Pool = WorkerPool<MaxWorkers, MaxCallers>;
    using Worker = PoolWorker<MaxWorkers, MaxCallers>;
    using Seat = WorkerSeat<MaxWorkers, MaxCallers>;

    // Builds the pool, then the seats, and each seat below the count of the
    // workers of the plan starts its thread.
    template <class Ctx>
        requires CtxRunsWorkerPool<Ctx>
    PoolHost(HostKey<MaxWorkers, MaxCallers> /*key*/, Ctx const& ctx, ::fixy::thread::ThreadOptions const& options,
             WorkerPlan<MaxWorkers> const& plan) noexcept
        : PoolHost(ctx, options, plan, plan, std::make_index_sequence<MaxWorkers>{}) {}

    // The same host, whose seats take the masks of the plan.  The pool keeps the workers
    // of the plan alone.
    template <class Ctx>
        requires CtxRunsWorkerPool<Ctx>
    PoolHost(HostKey<MaxWorkers, MaxCallers> /*key*/, Ctx const& ctx, ::fixy::thread::ThreadOptions const& options,
             HostPlan<MaxWorkers> const& plan) noexcept
        : PoolHost(ctx, options, plan.workers, plan, std::make_index_sequence<MaxWorkers>{}) {}

    PoolHost(PoolHost const&) = delete("each seat borrows the pool of the host at one address");
    PoolHost& operator=(PoolHost const&) = delete("each seat borrows the pool of the host at one address");
    ~PoolHost() = default;

    // Runs body(worker) on the calling thread as the worker of a caller slot,
    // and gives the value of the body (the callers).  The value holds no
    // borrow, so no Ref of the worker of the run leaves it (PoolRunBody of
    // WorkerPool.h).  A caller that finds each slot claimed runs the body
    // alone, with no wait, and so does each caller in a child of a fork (the
    // fork).  Complexity: the body.
    template <class Ctx, class Body>
        requires CtxVisitsPool<Ctx> && PoolRunBody<std::remove_reference_t<Body>, Worker>
    [[nodiscard]] auto run(Ctx const& ctx, Body&& body) const noexcept {
        ::foundation::linear::lend_kept(body);
        // A body that a const call runs goes in as a const object, as at
        // run_worker_pool, so no call writes a View that it holds by value.  The
        // door moves no body, also not one that std::move gives, so the check
        // reads each body as one that the caller keeps.
        using Named = std::remove_reference_t<Body>;
        using Called = std::conditional_t<PoolRunBody<Named const, Worker>, Named const&, Named&>;
        constexpr ::foundation::closure::ClosureVerdict verdict =
            ::foundation::closure::check_closure(^^Called, host_run_policy, "PoolHost::run");
        static_assert(verdict.is_admitted(), verdict);
        std::remove_reference_t<Called>& called = body;
        if (!has_seats_here_()) [[unlikely]] {
            return pool_.serve_alone(called);
        }
        return pool_.serve_visitor(ctx, called);
    }

    // The count of the seats that serve a run of the calling process: 0 in a
    // child of a fork (the fork).
    [[nodiscard]] std::uint32_t workers() const noexcept { return has_seats_here_() ? pool_.workers() : 0; }

    // The steals and the futex wakes that the workers and the callers made, for
    // a test and a bench.
    [[nodiscard]] std::uint64_t count_steals(::foundation::effects::cap::Nondet nondet) const noexcept {
        return pool_.count_steals(nondet);
    }
    [[nodiscard]] std::uint64_t count_wakes(::foundation::effects::cap::Nondet nondet) const noexcept {
        return pool_.count_wakes(nondet);
    }
    // The budget of the spin of a seat before its park, for a test and a bench.
    [[nodiscard]] ::foundation::os::WaitBudget park_budget() const noexcept { return pool_.park_budget(); }

    // The budget of the stay of a seat, for a test and a bench (the stay of a member of
    // fixy/concurrent/WorkerPool.h).
    [[nodiscard]] ::foundation::os::WaitBudget stay_budget() const noexcept { return pool_.stay_budget(); }

    // The first refused start of a seat, with the count of the seats that
    // started, or no value when each seat started.  Complexity: O(workers).
    [[nodiscard]] ::foundation::core::Option<RefusedSeats> refused_seats() const noexcept {
        ::foundation::core::Option<::foundation::os::Errno> first{};
        std::uint32_t started = 0;
        for (std::uint32_t index = 0; index < pool_.workers(); ++index) {
            ::foundation::core::Option<::foundation::os::Errno> refused = seat_(index).refused_start();
            if (refused.is_none()) {
                ++started;
            } else if (first.is_none()) {
                first = std::move(refused);
            }
        }
        if (first.is_none()) return ::foundation::core::none;
        return ::foundation::core::Option<RefusedSeats>::some(
            RefusedSeats{std::move(first).expect("the error of the first refused seat"), started});
    }

private:
    template <class Ctx, class Plan, std::size_t... Is>
    PoolHost(Ctx const& ctx, ::fixy::thread::ThreadOptions const& options, WorkerPlan<MaxWorkers> const& workers,
             Plan const& plan, std::index_sequence<Is...> /*seats*/) noexcept
        : pool_{PoolKey<MaxWorkers, MaxCallers>{}, ctx, workers,
                detail::member_cpus_of(cpus_of_seats_(options, plan, workers.count()), workers.count() + 1)},
          seats_{Seat{SeatKey<MaxWorkers, MaxCallers>{}, lend_pool_(pool_), static_cast<std::uint32_t>(Is), ctx,
                      seat_options(plan, options, static_cast<std::uint32_t>(Is)), workers.count()}...} {}

    // The CPUs of all seats together, or none for seats that take the CPUs of the
    // starter.  Complexity: linear in the seats.
    template <class Plan>
    [[nodiscard]] static ::foundation::algebra::lattices::AffinityMask
    cpus_of_seats_(::fixy::thread::ThreadOptions const& options, Plan const& plan, std::size_t seats) noexcept {
        ::foundation::algebra::lattices::AffinityMask cpus{};
        for (std::uint32_t seat = 0; seat < seats; ++seat)
            cpus = ::foundation::algebra::lattices::AffinityLattice::join(cpus,
                                                                          seat_options(plan, options, seat).affinity);
        return cpus;
    }

    // The Ref of the pool that each seat holds (the seats).
    [[nodiscard]] static typename Seat::PoolRef lend_pool_(Pool const& pool) noexcept {
        return ::foundation::core::WorkerPoolRefDoor::lend_<SeatBrand<Pool>>(pool);
    }

    // The seat of a worker.  The index is checked, so no reference leaves the
    // row.
    [[nodiscard]] Seat const& seat_(std::uint32_t index) const noexcept {
        return seats_
            [::foundation::core::Index<MaxWorkers>::check(index).expect("a worker of the host has a seat").raw()];
    }

    // True when the seats run in the calling process: no fork came between
    // the mint and this read (the fork).  One acquire load.
    [[nodiscard]] bool has_seats_here_() const noexcept { return ::foundation::os::current_fork_epoch() == epoch_; }

    // The epoch of the fork of the process of the mint, which armed it.
    ::foundation::os::ForkEpoch const epoch_{::foundation::os::current_fork_epoch()};
    Pool const pool_;
    Seat seats_[MaxWorkers];
};

// Starts a host of one seat for each worker of the plan, and gives its Box,
// or the RefusedSeats of the first seat that did not start (the seats).  The
// host of a refusal ends in the mint and joins each seat that started.  The
// mint arms the epoch of a fork first (the fork), and a refused arm is the
// refusal of each seat.  Complexity: one start of a thread for each worker of
// the plan.
template <std::size_t MaxWorkers, std::size_t MaxCallers, class Ctx, class Plan>
    requires CtxStartsPoolHost<Ctx, Plan, MaxWorkers>
[[nodiscard]] ::foundation::core::Result<::foundation::core::Box<PoolHost<MaxWorkers, MaxCallers>>, RefusedSeats>
mint_pool_host(Ctx const& ctx, ::fixy::thread::ThreadOptions const& options, Plan const& plan) noexcept {
    using Host = PoolHost<MaxWorkers, MaxCallers>;
    using Answer = ::foundation::core::Result<::foundation::core::Box<Host>, RefusedSeats>;
    ::foundation::core::Result<::foundation::core::Unit, ::foundation::os::Errno> armed =
        ::foundation::os::arm_fork_epoch();
    if (armed.is_err()) [[unlikely]] {
        return Answer{
            ::foundation::core::err(RefusedSeats{std::move(armed).err().expect("a refused arm holds its error"), 0})};
    }
    ::foundation::core::Box<Host> host = ::foundation::core::mint_box<Host>(
        ::foundation::effects::extract_bare_from_ctx<::foundation::effects::Effect::Alloc>(ctx),
        HostKey<MaxWorkers, MaxCallers>{}, ctx, options, plan);
    ::foundation::core::Option<RefusedSeats> refusal = host->refused_seats();
    if (refusal.is_some()) return Answer{::foundation::core::err(std::move(refusal).expect("a refusal of a seat"))};
    return Answer{std::move(host)};
}

}  // namespace fixy::concurrent
