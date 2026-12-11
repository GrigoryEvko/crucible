// The membarrier door of fixy/os/Membarrier.h: the registration of the
// process for the expedited barrier, one time for the process, and the
// barrier, through the raw system call primitive of foundation/os/Syscall.h.
// The command words come from foundation/os/MembarrierWords.h, so this file
// includes no header of the kernel and no header of the C library.

#include <fixy/os/Membarrier.h>

#include <foundation/Platform.h>
#include <foundation/core/Atomic.h>
#include <foundation/core/Fatal.h>
#include <foundation/os/MembarrierWords.h>
#include <foundation/os/Syscall.h>

#include <cstdint>

namespace fixy::membarrier::detail {

// The registration of the process, one state for the process whatever shared
// library mints a barrier: zero before the first registration that the kernel
// took, and one after it.  A refused registration leaves zero, so a later
// mint asks the kernel again.
CRUCIBLE_PROCESS_WIDE inline constinit ::foundation::core::Atomic<std::uint32_t> g_is_registered{0};

::foundation::core::Result<::foundation::core::Unit, ::foundation::os::Errno>
membarrier_sys(MembarrierKey key, std::uint32_t command) noexcept {
    // The flags word: the kernel takes no flag for the two commands of the
    // door.
    constexpr unsigned kNoFlags = 0;
    return ::foundation::os::unit_of(::foundation::os::raw_syscall(::fixy::granted_call(key), command, kNoFlags));
}

::foundation::core::Result<::foundation::core::Unit, ::foundation::os::Errno>
register_private_expedited(MembarrierKey key) noexcept {
    if (g_is_registered.load_acquire() != 0) return ::foundation::core::Unit{};
    return membarrier_sys(key, ::foundation::os::kMembarrierRegisterPrivateExpedited)
        .match(
            [](::foundation::core::Unit unit) noexcept
                -> ::foundation::core::Result<::foundation::core::Unit, ::foundation::os::Errno> {
                g_is_registered.store_release(1);
                return unit;
            },
            [](::foundation::os::Errno error) noexcept
                -> ::foundation::core::Result<::foundation::core::Unit, ::foundation::os::Errno> {
                return ::foundation::core::err(error);
            });
}

void private_expedited(MembarrierKey key) noexcept {
    membarrier_sys(key, ::foundation::os::kMembarrierPrivateExpedited)
        .match([](::foundation::core::Unit) noexcept {},
               [](::foundation::os::Errno) noexcept {
                   ::foundation::core::fatal("the membarrier door: the kernel refused the expedited barrier of a "
                                             "process that registered for it");
               });
}

}  // namespace fixy::membarrier::detail
