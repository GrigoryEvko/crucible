// The door file of the barrier of the process (foundation/os/ProcessBarrier.h): the
// registration, one time for the process, and the barrier, through the raw primitive of
// foundation/os/Syscall.h.  The command words come from foundation/os/MembarrierWords.h, so
// this file includes no header of the kernel and no header of the C library.

#include <foundation/os/ProcessBarrier.h>

#include <foundation/NoObject.h>
#include <foundation/Platform.h>
#include <foundation/core/Atomic.h>
#include <foundation/core/Fatal.h>
#include <foundation/os/MembarrierWords.h>
#include <foundation/os/Syscall.h>

#include <cstdint>

namespace foundation::os {

namespace detail {

// The source of the key of the membarrier call of this file (SyscallKey of
// foundation/os/Syscall.h).  A recall in the allocator runs with no context, so no mint takes
// the key from one.  The class is defined only in this file, so only this file makes the key.
// No object of the class exists.
class ProcessBarrierKey final : ::foundation::NoObject<ProcessBarrierKey> {
public:
    [[nodiscard]] static constexpr SyscallKey<Syscall::membarrier> make_() noexcept {
        return SyscallKey<Syscall::membarrier>{};
    }
};

// The maker of the proof, which the registration calls after the kernel took it.  No object of
// the class exists.
class ProcessBarrierDoor final : ::foundation::NoObject<ProcessBarrierDoor> {
public:
    [[nodiscard]] static constexpr ProcessBarrier make_() noexcept { return ProcessBarrier{}; }
};

}  // namespace detail

// The registration of the process, one state for the process whatever shared library asks for
// it (CRUCIBLE_PROCESS_WIDE of foundation/Platform.h): zero before the first registration that
// the kernel took, and one after it.  A refused registration leaves zero, so a later call asks
// the kernel again.
CRUCIBLE_PROCESS_WIDE inline constinit core::Atomic<std::uint32_t> process_barrier_registered_{0};

namespace {

// Issues the call with the command word, and gives unit or the Errno of the kernel.  The
// kernel takes no flag for the two commands of this file.
[[nodiscard]] core::Result<core::Unit, Errno> issue_membarrier(std::uint32_t command) noexcept {
    constexpr std::uint32_t kNoFlags = 0;
    return unit_of(raw_syscall(detail::ProcessBarrierKey::make_(), Word{command}, Word{kNoFlags}));
}

}  // namespace

core::Result<ProcessBarrier, Errno> register_process_barrier() noexcept {
    if (process_barrier_registered_.load_acquire() == 0) {
        CRUCIBLE_TRY(registered, issue_membarrier(kMembarrierRegisterPrivateExpedited));
        static_cast<void>(registered);
        process_barrier_registered_.store_release(1);
    }
    return detail::ProcessBarrierDoor::make_();
}

core::Result<core::Unit, Errno> ProcessBarrier::try_run() const noexcept {
    return issue_membarrier(kMembarrierPrivateExpedited);
}

void ProcessBarrier::run() const noexcept {
    try_run().match([](core::Unit) noexcept {},
                    [](Errno) noexcept {
                        core::fatal("foundation: the kernel refused the expedited barrier of a process that registered "
                                    "for it (membarrier)");
                    });
}

}  // namespace foundation::os
