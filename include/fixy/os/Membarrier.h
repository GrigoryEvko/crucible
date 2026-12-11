#pragma once

// The membarrier door: a barrier on each running thread of the process
// (membarrier(2) with MEMBARRIER_CMD_PRIVATE_EXPEDITED).  It is the heavy
// side of the asymmetric fence of fixy/concurrent/AsymmetricFence.h.
//
// Barrier
//   ExpeditedBarrier::run() returns after each CPU that runs a thread of the
//   process passed a full memory barrier.  A thread that does not run passes
//   one at its next switch into the process.  So a store that any thread of
//   the process made before the call is visible to a load of the caller after
//   it, or a load of that thread after the call reads each store that the
//   caller made before it.  The cost is one system call and one interrupt of
//   each CPU that runs a thread of the process, some microseconds, paid by
//   the caller alone.
//
// Registration
//   The kernel runs the expedited command only for a process that registered
//   for it (MEMBARRIER_CMD_REGISTER_PRIVATE_EXPEDITED).  The mint registers
//   the process one time: a process-wide state in src/fixy/os/Membarrier.cpp
//   records the registration, and a later mint issues no call.  A second
//   registration of a process changes nothing, so two mints that race both
//   register, and both succeed.
//
// Kernel floor
//   membarrier came in 4.3, and its expedited command and that registration
//   came in 4.14.  The call is a feature call of foundation/os/KernelFloor.h:
//   an older kernel gives enosys, and a seccomp filter can give eperm or
//   enosys.  The mint gives that Errno to its caller, which takes a fence on
//   each side in place of the barrier (fixy/concurrent/AsymmetricFence.h).
//
// The door function membarrier_sys issues the one system call through
// foundation::os::raw_syscall with the grant key of the call
// (fixy/os/GrantKey.h), so the rule syscalls reads the call from the type
// of the key.  Its body is in src/fixy/os/Membarrier.cpp, and the door
// includes no header of the kernel.

#include <fixy/os/GrantKey.h>
#include <foundation/NoObject.h>
#include <foundation/core/Choice.h>
#include <foundation/effects/Ctx.h>
#include <foundation/os/Errno.h>

#include <cstdint>

namespace fixy::membarrier {

// The key of the membarrier call.
using MembarrierKey = ::fixy::GrantKey<::fixy::atom::syscall::SyscallId::membarrier>;

namespace detail {

// Issues the membarrier call with the command word, and gives unit or the
// Errno of the kernel.
[[nodiscard]] ::foundation::core::Result<::foundation::core::Unit, ::foundation::os::Errno>
membarrier_sys(MembarrierKey key, std::uint32_t command) noexcept;

// Registers the process for the expedited barrier, one time for the process.
// Returns unit when the process is registered, or the Errno of the kernel.
[[nodiscard]] ::foundation::core::Result<::foundation::core::Unit, ::foundation::os::Errno>
register_private_expedited(MembarrierKey key) noexcept;

// Runs the expedited barrier.  The process is registered, so the kernel
// refuses no call, and a refusal ends the process.
void private_expedited(MembarrierKey key) noexcept;

}  // namespace detail

// A context that can mint the barrier: its row admits the call.
template <class Ctx>
concept CtxAdmitsMembarrier =
    ::foundation::effects::IsCtx<Ctx> && ::fixy::ContextAdmitsCall<::fixy::atom::syscall::SyscallId::membarrier, Ctx>;

class BarrierDoor;

// The proof that the process registered for the expedited barrier, with the
// key of the call.  Only mint_expedited_barrier builds one, through the door
// below.  The proof holds no resource, so a copy of it is permitted.
class ExpeditedBarrier final {
public:
    // Runs a barrier on each running thread of the process (the barrier).
    // Complexity: one system call, and one interrupt of each CPU that runs a
    // thread of the process.
    void run() const noexcept { detail::private_expedited(key_); }

private:
    explicit constexpr ExpeditedBarrier(MembarrierKey key) noexcept : key_{key} {}

    friend class BarrierDoor;

    MembarrierKey key_;
};

template <class Ctx>
    requires CtxAdmitsMembarrier<Ctx>
[[nodiscard]] ::foundation::core::Result<ExpeditedBarrier, ::foundation::os::Errno>
mint_expedited_barrier(Ctx const& ctx) noexcept;

// The one maker of an ExpeditedBarrier.  Its member is private, and its one
// friend is mint_expedited_barrier, which calls it only after the
// registration of the process.  No object of the class exists.
class BarrierDoor final : ::foundation::NoObject<BarrierDoor> {
    [[nodiscard]] static constexpr ExpeditedBarrier make_(MembarrierKey key) noexcept { return ExpeditedBarrier{key}; }

    // A leading auto keeps the qualified name of the friend after a plain
    // word, so the parser does not read `Errno> ::fixy` as one name.
    template <class Ctx>
        requires CtxAdmitsMembarrier<Ctx>
    friend auto ::fixy::membarrier::mint_expedited_barrier(Ctx const& ctx) noexcept
        -> ::foundation::core::Result<ExpeditedBarrier, ::foundation::os::Errno>;
};

// Registers the process one time, and gives the proof of the barrier, or the
// Errno of a kernel that refuses the registration (the kernel floor).
template <class Ctx>
    requires CtxAdmitsMembarrier<Ctx>
[[nodiscard]] ::foundation::core::Result<ExpeditedBarrier, ::foundation::os::Errno>
mint_expedited_barrier(Ctx const& ctx) noexcept {
    MembarrierKey const key = ::fixy::mint_grant_key<::fixy::atom::syscall::SyscallId::membarrier>(ctx);
    return detail::register_private_expedited(key).match(
        [key](::foundation::core::Unit) noexcept
            -> ::foundation::core::Result<ExpeditedBarrier, ::foundation::os::Errno> {
            return BarrierDoor::make_(key);
        },
        [](::foundation::os::Errno error) noexcept
            -> ::foundation::core::Result<ExpeditedBarrier, ::foundation::os::Errno> {
            return ::foundation::core::err(error);
        });
}

}  // namespace fixy::membarrier
