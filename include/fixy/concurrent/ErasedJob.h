#pragma once

// A job whose type a pool erases, so a thief on another thread can run it.
//
//   JoinHalf{body}    the second half of a join, which holds the body and the
//                     place of its value
//   frame.publish(key, half, control)
//                     binds the job of the slot of a frame of a pool to the
//                     half, whose body takes an Arg (JobFrame of
//                     fixy/concurrent/WorkerPool.h)
//   shared.bind(body) binds the job of a grain loop to body
//   slot.run(arg)     calls body(arg)
//
// The two routes
//   A pool that steals work hands the second half of a join to a thief: an
//   object in the stack of the joiner, which another thread runs.  A grain
//   loop of a pool hands its ranges to the members of the call in the same
//   way: the job of the call is an object in the stack of the caller, which
//   each member of the call runs (SharedJobSlot below).  The base refuses
//   each other route for that.  A store of the address of a local frame into
//   a longer object is a finding of the rule view-escape.  An ErasedAddress
//   is no AtomicValue, and the walk of foundation/Transfer.h reads no value
//   behind type erasure, so no cell hands an erased address to a second
//   thread.  An ErasedJob is the one erased value that crosses threads, for
//   two reasons:
//     - Its slot binds it only to a half whose body passes the closure check
//       of a job (half_job_policy below).  So each borrow of the body is one
//       that two threads can use at the same time, and each value that it
//       owns refers to nothing that the other half can write.
//     - The joiner keeps the body alive until the thief ends it: a join of
//       fixy/concurrent/WorkerPool.h returns only after the thief opened the
//       latch of the frame of the job, on each path.
//   The job holds the erased address of the body and a thunk of its type.  It
//   has the shape of CallRef of foundation/core/CallRef.h: no copy, no move,
//   no assignment and no object on the heap.  So it lives in its slot, no
//   channel and no Box carries it away from the frame of its body, and no
//   move leaves a runnable job behind.  It states no transfer fact.  Its
//   empty state, with no body, is private, only its slot builds it, and only
//   its slot binds it to a body.  A run of an empty job ends the process.
//
//   The job of a grain loop takes the same two reasons in their shared form:
//     - SharedJobSlot binds it only to a const body that passes the closure
//       check of a body of a grain (pool_grain_policy below), because each
//       member of the call runs the one body at the same time.
//     - The caller keeps the body alive until each member that took a part
//       of the call settled it: a grain loop of WorkerPool.h returns only
//       when the count of the pending parts of its slot is zero.
//
// Value of a stolen half
//   The thief writes the value into the half, in the frame of the join, and
//   opens the latch with release order.  The joiner reads it after it saw the
//   open with acquire order.  So a value needs no block of the heap and no
//   Atomic of the caller.  The value has no cache line of its own: the thief
//   writes it one time, right before the open, and the joiner writes the
//   frames of its first half meanwhile, which lie elsewhere.  A line for each
//   value made a tree of 1,024 small leaves on seven seats 5 % slower.
//
// The slot
//   JobSlot<Arg> holds one job, a plain part of a frame of a pool.  The
//   protocol of the pool hands the job from the joiner to one thief: the
//   joiner binds it before the release push of its deque, the thief runs it
//   after the acquire steal, and the joiner binds the next job only after the
//   thief opened the latch of the frame.  The frame reaches the slot only
//   through its doors that take the key of the publisher and the key of the
//   thief (JobFrame of fixy/concurrent/WorkerPool.h).
//
//   SharedJobSlot<Arg> holds the job of one grain loop.  The caller binds it
//   before the release post of each ticket of the call, a member runs it
//   after the acquire take of its ticket, and the caller binds the next job
//   only after its wait read zero pending parts (RangeSlot of
//   fixy/concurrent/RangeCall.h).

#include <fixy/os/ThreadTasks.h>
#include <foundation/Closure.h>
#include <foundation/Linear.h>
#include <foundation/Pinned.h>
#include <foundation/Platform.h>
#include <foundation/core/CallRef.h>
#include <foundation/core/Choice.h>

#include <type_traits>
#include <utility>

namespace fixy::concurrent {

// The policy of the body of a job of a join (foundation/Closure.h): the two
// halves run at the same time, one on the joiner and one on a thief, each one
// time, and the door checks each half alone.  So a value that a half owns is
// SendableBeside, and its borrows take the rules of a body among others
// (rule 10 of the closure check).
inline constexpr ::foundation::closure::DoorPolicy half_job_policy{
    .crossing = ::foundation::closure::Crossing::JoinedHalves,
    .calls = ::foundation::closure::QttGrade::One,
    .stores = ::foundation::closure::BodyStores::Refused,
};

// The policy of a half at join: the one of its job, and the half cannot wait
// for the other one (rule 13 of the closure check, the independent halves of
// fixy/concurrent/WorkerPool.h).
inline constexpr ::foundation::closure::DoorPolicy join_half_policy{
    .crossing = half_job_policy.crossing,
    .calls = half_job_policy.calls,
    .stores = half_job_policy.stores,
    .waits = ::foundation::closure::SiblingWaits::Refused,
};

// The policy of a body of a grain and of the job of a grain loop: the members
// of a call call the one object of the body at the same time, many times each
// (calls_one_object_concurrently of foundation/Closure.h).  So a value that the
// body owns is read by many threads at the same time, and it must be Shareable
// as well as Sendable.
inline constexpr ::foundation::closure::DoorPolicy pool_grain_policy{
    .crossing = ::foundation::closure::Crossing::ConcurrentThreads,
    .calls = ::foundation::closure::QttGrade::Omega,
    .stores = ::foundation::closure::BodyStores::Refused,
    .calls_one_object_concurrently = true,
};

// The policy of a map of a reduce of the grains: the one of a grain, and a map
// cannot wait for the map of another grain (rule 13 of the closure check, the
// grains of fixy/concurrent/WorkerPool.h).  A map leaves its result as its value.
inline constexpr ::foundation::closure::DoorPolicy pool_map_policy{
    .crossing = pool_grain_policy.crossing,
    .calls = pool_grain_policy.calls,
    .stores = pool_grain_policy.stores,
    .calls_one_object_concurrently = pool_grain_policy.calls_one_object_concurrently,
    .waits = ::foundation::closure::SiblingWaits::Refused,
};

// The value of a half of a join: what the half gives, or Unit for a half that
// gives nothing (body_value_t of foundation/core/Choice.h).
template <class Body, class Arg>
using half_value_t = ::foundation::core::body_value_t<::foundation::linear::lent_result_t<Body&, Arg&>>;

// A half of a join: it takes the worker that runs it by reference, does not
// throw, and gives no value, or a value that can cross to the thread of the
// joiner and that holds no borrow, as the value of a body of run_joined
// (fixy/os/ThreadTasks.h).  The worker is a local of the thief, so a Ref of it
// in the value would dangle.
template <class Body, class Arg>
concept JoinBody =
    ::foundation::linear::LentNothrowCall<Body&, Arg&> && ::fixy::thread::detail::JoinedValue<half_value_t<Body, Arg>>;

// A body of a job of a join: a half that is not const and that passes the
// closure check of a job.  The check reads the body as an object that ends with
// its one run.  So the half of the job owns the body (JoinHalf below).
template <class Body, class Arg>
concept HalfJobBody = JoinBody<Body, Arg> && !std::is_const_v<Body>
                   && ::foundation::closure::check_closure(^^Body, half_job_policy, "JobSlot::bind").is_admitted();

// The second half of a join, in the frame of the join: the body, and the place
// of its value (the value of a stolen half).  The thief or the joiner calls it
// one time, and the joiner takes the value after that call ended.  Nobody reads
// the body after its run, because no door gives it back.
template <class Body, class Arg>
class JoinHalf final : ::foundation::Pinned<JoinHalf<Body, Arg>> {
public:
    using Value = half_value_t<Body, Arg>;

    constexpr explicit JoinHalf(Body&& body) noexcept : body_{static_cast<Body&&>(body)} {}

    // The run of the half on the thread of worker.
    void operator()(Arg& worker) noexcept {
        if constexpr (kGivesValue) {
            value_ = Place::some(::foundation::linear::call_lent(body_, worker));
        } else {
            ::foundation::linear::call_lent(body_, worker);
        }
    }

    // The joiner, after the run ended: the value of the half.
    [[nodiscard]] Value take_value() && noexcept {
        if constexpr (kGivesValue) {
            return std::move(value_).expect("a half of a join ran one time");
        } else {
            return Value{};
        }
    }

private:
    static constexpr bool kGivesValue = !std::is_void_v<::foundation::linear::lent_result_t<Body&, Arg&>>;
    using Place = std::conditional_t<kGivesValue, ::foundation::core::Option<Value>, ::foundation::core::Unit>;

    Body body_;
    [[no_unique_address]] Place value_{};
};

template <class Arg>
class JobSlot;

template <class Arg>
class SharedJobSlot;

// The frame of one depth of one worker of a pool (fixy/concurrent/WorkerPool.h).
template <class Arg, class Owner>
class JobFrame;

// The job (the two routes).
template <class Arg>
class [[nodiscard]] ErasedJob final {
public:
    ErasedJob(ErasedJob const&) = delete("a job lives in its slot.  A copy could outlive its body");
    ErasedJob(ErasedJob&&) = delete("a job lives in its slot.  A move could carry it out of the frame of its body, "
                                    "and the job that the move left would stay runnable");
    ErasedJob& operator=(ErasedJob const&) = delete("a job lives in its slot, and only its slot binds it");
    ErasedJob& operator=(ErasedJob&&) = delete("a job lives in its slot, and only its slot binds it");
    ~ErasedJob() = default;

    static void* operator new(decltype(sizeof(0))) = delete("a job lives in its slot, not on the heap");
    static void* operator new[](decltype(sizeof(0))) = delete("a job lives in its slot, not on the heap");

    // Calls the body with arg.
    void run(Arg& arg) const noexcept {
        CRUCIBLE_FATAL_INVARIANT(thunk_ != nullptr);
        thunk_(address_, arg);
    }

private:
    using Thunk = void (*)(::foundation::core::ErasedAddress body, Arg& arg) noexcept;

    friend class JobSlot<Arg>;
    friend class SharedJobSlot<Arg>;

    // The empty job of a slot that holds no job yet (the two routes).
    constexpr ErasedJob() noexcept = default;

    // Binds the job to body, in place in its slot (the two routes).
    template <class Body>
    void bind_(Body& body) noexcept {
        address_ = ::foundation::core::mint_erased_address(body);
        thunk_ = &call_<Body>;
    }

    // Binds the shared job to body, in place in its slot (the two routes).  An
    // erased address holds no const object, so the slot erases the body, and
    // the thunk calls it through a const reference: each member of the call
    // calls the const call of the one body.
    template <class Body>
    void bind_shared_(Body& body) noexcept {
        address_ = ::foundation::core::mint_erased_address(body);
        thunk_ = &call_shared_<Body>;
    }

    template <class Body>
    static void call_(::foundation::core::ErasedAddress body, Arg& arg) noexcept {
        ::foundation::linear::call_lent(::foundation::core::detail::restore_erased_<Body>(body), arg);
    }

    template <class Body>
    static void call_shared_(::foundation::core::ErasedAddress body, Arg& arg) noexcept {
        Body const& callee = ::foundation::core::detail::restore_erased_<Body>(body);
        ::foundation::linear::call_lent(callee, arg);
    }

    ::foundation::core::ErasedAddress address_{};
    Thunk thunk_ = nullptr;
};

// The slot of one job (the slot).
template <class Arg>
class JobSlot : ::foundation::Pinned<JobSlot<Arg>> {
public:
    constexpr JobSlot() noexcept = default;

    // The thief: runs the job with arg.
    void run(Arg& arg) const noexcept { job_.run(arg); }

private:
    template <class FrameArg, class Owner>
    friend class JobFrame;

    // The joiner: binds the job of its next frame to half (the two routes).  The
    // body of the half can keep a borrow of its own frame in a member, and
    // nobody reads that member after the run (JoinHalf above).  Only a JobFrame
    // calls the door, with the key of the publisher.  Complexity: O(1).
    template <class Body>
        requires HalfJobBody<Body, Arg>
    void bind_(JoinHalf<Body, Arg>& half) noexcept {
        job_.bind_(half);
    }

    ErasedJob<Arg> job_{};
};

// A body of a shared job: the members of a call call the one object at the
// same time through a const reference, so it takes an Arg by reference
// through a const reference, does not throw, gives no value, and passes the
// closure check of a body of a grain, as the const object that the slot calls.
template <class Body, class Arg>
concept SharedJobBody =
    ::foundation::linear::LentNothrowCall<Body const&, Arg&>
    && std::is_void_v<::foundation::linear::lent_result_t<Body const&, Arg&>> && !std::is_const_v<Body>
    && ::foundation::closure::check_closure(^^Body const&, pool_grain_policy, "SharedJobSlot::bind").is_admitted();

// The slot of the job of one grain loop (the slot).  Each member of the call
// runs the one job through a const reference.
template <class Arg>
class SharedJobSlot : ::foundation::Pinned<SharedJobSlot<Arg>> {
public:
    constexpr SharedJobSlot() noexcept = default;

    // The caller: binds the job of its next call to body (the two routes).
    // Complexity: O(1).
    template <class Body>
        requires SharedJobBody<Body, Arg>
    void bind(Body& body) noexcept {
        job_.bind_shared_(body);
    }

    // A member of the call: runs the job with arg.
    void run(Arg& arg) const noexcept { job_.run(arg); }

private:
    ErasedJob<Arg> job_{};
};

}  // namespace fixy::concurrent
