#pragma once

// The membarrier door for a caller with a context: a barrier on each running thread of the
// process, for a context whose row admits the call.  It is the heavy side of the asymmetric
// fence of fixy/concurrent/AsymmetricFence.h.
//
//   mint_expedited_barrier(ctx)  the proof of the registration, or the Errno of the kernel
//   barrier.run()                the barrier
//
// foundation/os/ProcessBarrier.h holds the registration, the barrier and the rules of the
// kernel for the two.  This door adds the gate of the context alone, so the process has one
// registration, whatever layer asks for it first.  A mint whose registration the kernel
// refuses gives the Errno to its caller, which takes a fence on each side in place of the
// barrier.

#include <fixy/os/GrantKey.h>
#include <foundation/NoObject.h>
#include <foundation/core/Choice.h>
#include <foundation/effects/Ctx.h>
#include <foundation/os/Errno.h>
#include <foundation/os/ProcessBarrier.h>

namespace fixy::membarrier {

// A context that can mint the barrier: its row admits the call.
template <class Ctx>
concept CtxAdmitsMembarrier =
    ::foundation::effects::IsCtx<Ctx> && ::fixy::ContextAdmitsCall<::fixy::atom::syscall::SyscallId::membarrier, Ctx>;

class BarrierDoor;

// The proof that a context may run the barrier of the process.  Only mint_expedited_barrier
// builds one, through the door below.  The proof holds no resource, so a copy of it is
// permitted.
class ExpeditedBarrier final {
public:
    // Runs a barrier on each running thread of the process.  Complexity: one system call, and
    // one interrupt of each CPU that runs a thread of the process.
    void run() const noexcept { barrier_.run(); }

private:
    explicit constexpr ExpeditedBarrier(::foundation::os::ProcessBarrier barrier) noexcept : barrier_{barrier} {}

    friend class BarrierDoor;

    ::foundation::os::ProcessBarrier barrier_;
};

template <class Ctx>
    requires CtxAdmitsMembarrier<Ctx>
[[nodiscard]] ::foundation::core::Result<ExpeditedBarrier, ::foundation::os::Errno>
mint_expedited_barrier(Ctx const& ctx) noexcept;

// The one maker of an ExpeditedBarrier.  Its member is private, and its one
// friend is mint_expedited_barrier, which calls it only after the
// registration of the process.  No object of the class exists.
class BarrierDoor final : ::foundation::NoObject<BarrierDoor> {
    [[nodiscard]] static constexpr ExpeditedBarrier make_(::foundation::os::ProcessBarrier barrier) noexcept {
        return ExpeditedBarrier{barrier};
    }

    // A leading auto keeps the qualified name of the friend after a plain
    // word, so the parser does not read `Errno> ::fixy` as one name.
    template <class Ctx>
        requires CtxAdmitsMembarrier<Ctx>
    friend auto ::fixy::membarrier::mint_expedited_barrier(Ctx const& ctx) noexcept
        -> ::foundation::core::Result<ExpeditedBarrier, ::foundation::os::Errno>;
};

// Registers the process one time, and gives the proof of the barrier, or the
// Errno of a kernel that refuses the registration.
template <class Ctx>
    requires CtxAdmitsMembarrier<Ctx>
[[nodiscard]] ::foundation::core::Result<ExpeditedBarrier, ::foundation::os::Errno>
mint_expedited_barrier(Ctx const& /*ctx*/) noexcept {
    return ::foundation::os::register_process_barrier().map(
        [](::foundation::os::ProcessBarrier barrier) noexcept { return BarrierDoor::make_(barrier); });
}

}  // namespace fixy::membarrier
