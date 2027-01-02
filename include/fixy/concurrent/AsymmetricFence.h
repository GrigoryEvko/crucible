#pragma once

// The asymmetric fence: the two sides of one store-load order between a light
// thread that crosses it often and a heavy thread that crosses it rarely.  A
// producer that tests a parked word after each push is the light thread, and
// a consumer that parks is the heavy thread.
//
// Protocol
//   The light thread stores A, runs light(), and loads B.  The heavy thread
//   stores B, runs heavy(), and loads A.  Then at least one of the two loads
//   reads the store of the other thread.  So a consumer that stores its
//   parked word, runs heavy() and reads the head of its ring sees a push that
//   the producer made before its light(), or the producer reads the parked
//   word after its light() and wakes the consumer.  No wake is lost.
//
// Kinds
//   expedited  light() is a barrier of the compiler only: the load of B stays
//              after the store of A in the code, and the processor can still
//              run the load first.  heavy() is the expedited barrier of
//              fixy/os/Membarrier.h, which makes each running thread of the
//              process pass a full barrier.  So the store of A of a light
//              thread that ran before the barrier is visible to the heavy
//              thread, or the load of B of that thread runs after the barrier
//              and reads the store of B.  The light thread pays nothing more
//              than the order of its code.  The heavy thread pays one system
//              call and one interrupt of each CPU that runs a thread of the
//              process.
//   fenced     each side runs a sequentially consistent fence, as the event
//              count of fixy/concurrent/EventCount.h does.  It is the kind of
//              a process that the kernel refuses to register for the
//              expedited barrier: an older kernel, or a seccomp filter.
//   mint_asymmetric_fence chooses the kind one time.  The fence keeps it, and
//   a caller keeps the fence beside the words of its protocol, so light()
//   reads one field of the object of its caller and no global.  The branch
//   of light() on the kind takes the same arm at each call.
//
// Late registration
//   The registration of a process with some threads waits for each CPU, which
//   takes 10 to 50 ms (the registration of foundation/os/ProcessBarrier.h).
//   mint_late_asymmetric_fence does not wait: it asks the kernel for the
//   commands and gives the expedited kind, and another thread of the owner
//   registers later.  The light side is the same from the start, so the light
//   thread never reads whether the registration ended.
//     is_ready()  true when the heavy side can run: the registration ended, or
//                 the kind is fenced.  It stays true after that.
//   heavy() of a fence that is not ready has no barrier to run, and a fence of
//   its own processor does not order a light thread.  So it ends the process.
//   A heavy thread asks is_ready() first, and until then it takes a form that a
//   missed light side cannot block, such as the brief park of
//   fixy/concurrent/ParkWord.h.  A registration that the kernel refuses after a
//   good answer leaves the fence not ready for ever, so that form must be right
//   for the whole life of the owner.
//
// Choice of a kind
//   The expedited kind is for a light thread on a hot path, such as the record
//   of an op.  Where each light side is rare too, the fenced kind costs less:
//   the heavy side then makes no system call and interrupts no CPU, and a light
//   side pays one fence of its processor.  as_fenced() gives that kind for a
//   second protocol of the same owner.
//
// The barrier of the compiler is __atomic_signal_fence, and the fence of the
// processor is __atomic_thread_fence, so no caller writes the asm of either.

#include <fixy/os/Membarrier.h>
#include <foundation/Platform.h>
#include <foundation/core/Choice.h>
#include <foundation/effects/Ctx.h>

#include <cstdint>

namespace fixy::concurrent {

// The kind of an asymmetric fence (the kinds).
enum class FenceKind : std::uint8_t {
    expedited = 0,
    fenced = 1,
};

class AsymmetricFence;

template <class Ctx>
    requires ::fixy::membarrier::CtxAdmitsMembarrier<Ctx>
[[nodiscard]] AsymmetricFence mint_asymmetric_fence(Ctx const& ctx) noexcept;

template <class Ctx>
    requires ::fixy::membarrier::CtxAdmitsMembarrier<Ctx>
[[nodiscard]] AsymmetricFence mint_late_asymmetric_fence(Ctx const& ctx) noexcept;

template <class Ctx>
    requires ::foundation::effects::IsCtx<Ctx>
[[nodiscard]] AsymmetricFence mint_fenced_fence(Ctx const& ctx) noexcept;

// The two sides of one store-load order (the protocol).  The fence holds no
// resource, so a copy of it is permitted.
class AsymmetricFence final {
public:
    // The kind that the mint chose.
    [[nodiscard]] FenceKind kind() const noexcept { return kind_; }

    // The light side: between the store and the load of the light thread.
    CRUCIBLE_INLINE void light() const noexcept {
        if (kind_ == FenceKind::fenced) [[unlikely]] {
            __atomic_thread_fence(__ATOMIC_SEQ_CST);
            return;
        }
        __atomic_signal_fence(__ATOMIC_SEQ_CST);
    }

    // True when the heavy side can run (the late registration).  The answer
    // never goes back to false.  Complexity: at most one load.
    [[nodiscard]] bool is_ready() const noexcept {
        return kind_ == FenceKind::fenced || barrier_.is_some() || ::foundation::os::has_process_barrier();
    }

    // The heavy side: between the store and the load of the heavy thread.  A
    // fence that is not ready ends the process (the late registration).
    // Complexity: for the kind expedited, one system call and one interrupt of
    // each CPU that runs a thread of the process.
    void heavy() const noexcept {
        if (kind_ == FenceKind::fenced) {
            __atomic_thread_fence(__ATOMIC_SEQ_CST);
            return;
        }
        barrier_.match([](::fixy::membarrier::ExpeditedBarrier const& barrier) noexcept { barrier.run(); },
                       []() noexcept {
                           ::foundation::os::find_process_barrier()
                               .expect("the heavy side of a late fence runs after the registration of the process: "
                                       "ask is_ready() first")
                               .run();
                       });
    }

    // The fenced kind, whatever the kind of this fence is, for a protocol whose
    // light side is rare (the choice of a kind).
    [[nodiscard]] AsymmetricFence as_fenced() const noexcept { return AsymmetricFence{FenceKind::fenced, {}}; }

private:
    constexpr AsymmetricFence(FenceKind kind,
                              ::foundation::core::Option<::fixy::membarrier::ExpeditedBarrier> barrier) noexcept
        : kind_{kind}, barrier_{barrier} {}

    template <class Ctx>
        requires ::fixy::membarrier::CtxAdmitsMembarrier<Ctx>
    friend AsymmetricFence mint_asymmetric_fence(Ctx const& ctx) noexcept;

    template <class Ctx>
        requires ::fixy::membarrier::CtxAdmitsMembarrier<Ctx>
    friend AsymmetricFence mint_late_asymmetric_fence(Ctx const& ctx) noexcept;

    template <class Ctx>
        requires ::foundation::effects::IsCtx<Ctx>
    friend AsymmetricFence mint_fenced_fence(Ctx const& ctx) noexcept;

    FenceKind kind_ = FenceKind::fenced;
    ::foundation::core::Option<::fixy::membarrier::ExpeditedBarrier> barrier_{};
};

// Gives the expedited kind when the process registers for the expedited
// barrier, and the fenced kind when the kernel refuses (the kinds).
template <class Ctx>
    requires ::fixy::membarrier::CtxAdmitsMembarrier<Ctx>
[[nodiscard]] AsymmetricFence mint_asymmetric_fence(Ctx const& ctx) noexcept {
    return ::fixy::membarrier::mint_expedited_barrier(ctx).match(
        [](::fixy::membarrier::ExpeditedBarrier barrier) noexcept {
            return AsymmetricFence{FenceKind::expedited,
                                   ::foundation::core::Option<::fixy::membarrier::ExpeditedBarrier>::some(barrier)};
        },
        [](::foundation::os::Errno /*refusal*/) noexcept { return AsymmetricFence{FenceKind::fenced, {}}; });
}

// Gives the expedited kind when the kernel names the expedited barrier, with no
// wait for a registration, and the fenced kind when it does not (the late
// registration).  The owner registers the process on another thread, with
// mint_expedited_barrier of fixy/os/Membarrier.h.
template <class Ctx>
    requires ::fixy::membarrier::CtxAdmitsMembarrier<Ctx>
[[nodiscard]] AsymmetricFence mint_late_asymmetric_fence(Ctx const& /*ctx*/) noexcept {
    bool const has_command = ::foundation::os::can_register_process_barrier();
    return AsymmetricFence{has_command ? FenceKind::expedited : FenceKind::fenced, {}};
}

// Gives the fenced kind, with no call of the kernel.  A test of a protocol
// runs it on each kind with this mint and mint_asymmetric_fence.
template <class Ctx>
    requires ::foundation::effects::IsCtx<Ctx>
[[nodiscard]] AsymmetricFence mint_fenced_fence(Ctx const& /*ctx*/) noexcept {
    return AsymmetricFence{FenceKind::fenced, {}};
}

}  // namespace fixy::concurrent
