#pragma once

// A job whose type a pool erases, so a thief on another thread can run it.
//
//   mint_erased_job<Arg>(body)   the job of body, which takes an Arg
//   job.run(arg)                 calls body(arg)
//
// The one route
//   A pool that steals work hands the second half of a join to a thief: an
//   object in the stack of the joiner, which another thread runs.  The base
//   refuses each other route for that.  A store of the address of a local
//   frame into a longer object is a finding of the rule view-escape.  An
//   ErasedAddress is no AtomicValue, and the walk of foundation/Transfer.h
//   reads no value behind type erasure, so no cell hands an erased address to
//   a second thread.  An ErasedJob is the one erased value that crosses
//   threads, and it states sendable{} for two reasons:
//     - Its one mint admits only a body that passes the closure check of a
//       body that runs at the same time as others (joined_concurrent_policy
//       of fixy/os/ThreadTasks.h).  So each borrow of the body is one that two
//       threads can use at the same time.
//     - The joiner keeps the body alive until the thief ends it: a join of
//       fixy/concurrent/WorkerPool.h returns only after the thief opened the
//       latch of the frame of the job, on each path.
//   The job holds the erased address of the body and a thunk of its type.  It
//   has no copy, so a slot holds one job at a time, and no door other than
//   run.  Its empty state, with no body, is private, and only its slot builds
//   it.  A run of an empty job ends the process.
//
// The slot
//   JobSlot<Arg> holds one job, a plain part of a frame of a pool.  The
//   protocol of the pool hands the job from the joiner to one thief: the
//   joiner puts it before the release push of its deque, the thief runs it
//   after the acquire steal, and the joiner puts the next job only after the
//   thief opened the latch of the frame.  So the slot states handoff_cell{} of
//   foundation/Transfer.h, and its job is Sendable.

#include <fixy/os/ThreadTasks.h>
#include <foundation/Closure.h>
#include <foundation/Linear.h>
#include <foundation/Pinned.h>
#include <foundation/Platform.h>
#include <foundation/Transfer.h>
#include <foundation/core/CallRef.h>

#include <type_traits>

namespace fixy::concurrent {

// A body of an erased job: it takes an Arg by reference, does not throw, and
// passes the closure check of a body that runs at the same time as others.
template <class Body, class Arg>
concept ErasableJobBody =
    std::is_nothrow_invocable_v<Body&, Arg&> && !std::is_const_v<Body>
    && ::foundation::closure::check_closure(^^Body, ::fixy::thread::joined_concurrent_policy, "mint_erased_job")
           .is_admitted();

template <class Arg>
class ErasedJob;

template <class Job>
class JobSlot;

template <class Arg, class Body>
    requires ErasableJobBody<Body, Arg>
[[nodiscard]] ErasedJob<Arg> mint_erased_job(Body& body) noexcept;

// The job (the one route).
template <class Arg>
class [[nodiscard]][[= ::foundation::transfer::sendable{}]] ErasedJob {
public:
    ErasedJob(ErasedJob const&) = delete("a slot holds one job at a time");
    ErasedJob& operator=(ErasedJob const&) = delete("a slot holds one job at a time");
    ErasedJob(ErasedJob&&) noexcept = default;
    ErasedJob& operator=(ErasedJob&&) noexcept = default;
    ~ErasedJob() = default;

    // Calls the body with arg.
    void run(Arg& arg) const noexcept {
        CRUCIBLE_FATAL_INVARIANT(thunk_ != nullptr);
        thunk_(address_, arg);
    }

private:
    using Thunk = void (*)(::foundation::core::ErasedAddress body, Arg& arg) noexcept;

    template <class A, class Body>
        requires ErasableJobBody<Body, A>
    friend ErasedJob<A> mint_erased_job(Body& body) noexcept;
    friend class JobSlot<ErasedJob>;

    // The empty job of a slot that holds no job yet (the one route).
    constexpr ErasedJob() noexcept = default;

    template <class Body>
    static void call_(::foundation::core::ErasedAddress body, Arg& arg) noexcept {
        ::foundation::linear::call_lent(::foundation::core::detail::restore_erased_<Body>(body), arg);
    }

    constexpr ErasedJob(::foundation::core::ErasedAddress address, Thunk thunk) noexcept
        : address_{address}, thunk_{thunk} {}

    ::foundation::core::ErasedAddress address_{};
    Thunk thunk_ = nullptr;
};

// The job of body, which takes an Arg (the one route).  Complexity: O(1).
template <class Arg, class Body>
    requires ErasableJobBody<Body, Arg>
[[nodiscard]] ErasedJob<Arg> mint_erased_job(Body& body) noexcept {
    return ErasedJob<Arg>{::foundation::core::mint_erased_address(body), &ErasedJob<Arg>::template call_<Body>};
}

// The slot of one job (the slot).
template <class Job>
class[[= ::foundation::transfer::handoff_cell{}]] JobSlot : ::foundation::Pinned<JobSlot<Job>> {
public:
    constexpr JobSlot() noexcept = default;

    // The joiner: puts the job of its next frame.
    void put(Job&& job) noexcept { job_ = static_cast<Job&&>(job); }

    // The thief: runs the job with arg.
    template <class Arg>
    void run(Arg& arg) const noexcept {
        job_.run(arg);
    }

private:
    Job job_{};
};

}  // namespace fixy::concurrent
