#pragma once

// What this process used, as the kernel counts it.
//
// read_page_faults(ctx) gives the minor and the major page faults of the process since its
// start (getrusage with RUSAGE_SELF).  The counts hold each thread of the process, also one
// that ended.  The kernel counts a fault at its end, so a fault that it tries again counts one
// time, and one that ends in a signal does not count.  A fault that the kernel itself makes on
// the memory of the process, such as in a read into a fresh page, counts too.
//
// The kernel counts the faults of each process in any case, so a reader of the growth between
// two reads adds no work to a fault.  Complexity: the kernel visits each thread of the process.

#include <fixy/atoms/Syscall.h>
#include <fixy/os/GrantKey.h>
#include <foundation/core/Choice.h>
#include <foundation/effects/Ctx.h>
#include <foundation/os/Errno.h>

#include <cstdint>

namespace fixy::process {

// The page faults of the process.
struct PageFaults final {
    // The faults that the kernel served from memory.
    std::uint64_t minor = 0;
    // The faults that read their page from a store, or that the kernel tried a second time.
    std::uint64_t major = 0;

    [[nodiscard]] constexpr bool operator==(PageFaults const&) const noexcept = default;
};

// The key of the read, for a holder that has no context there.  The holder mints the key from
// a context.
using PageFaultsKey = ::fixy::GrantKey<::fixy::atom::syscall::SyscallId::getrusage>;

template <class Ctx>
concept CtxMayReadPageFaults = ::fixy::ContextAdmitsCall<::fixy::atom::syscall::SyscallId::getrusage, Ctx>;

// The page faults since the start of the process.  The kernel itself never refuses the read, so
// an error is the one of a filter of system calls.
[[nodiscard]] ::foundation::core::Result<PageFaults, ::foundation::os::Errno>
read_page_faults(PageFaultsKey key) noexcept;

template <::foundation::effects::IsCtx Ctx>
    requires CtxMayReadPageFaults<Ctx>
[[nodiscard]] inline ::foundation::core::Result<PageFaults, ::foundation::os::Errno>
read_page_faults(Ctx const& ctx) noexcept {
    return read_page_faults(::fixy::mint_grant_key<::fixy::atom::syscall::SyscallId::getrusage>(ctx));
}

}  // namespace fixy::process
