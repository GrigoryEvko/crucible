// The identity door of fixy (fixy/os/Process.h).  It issues the raw primitive
// of foundation/os/Syscall.h: the kernel gives the id of the process and of the
// thread as a positive word and the effective user id as a word that is not
// negative, and the three calls cannot fail.
//
// These calls stand in an object of their own, apart from the child door of
// src/fixy/os/Process.cpp.  A link takes a whole member of an archive.  So a
// library that asks only for an id takes no fork of the C library in.

#include <fixy/os/Process.h>

#include <foundation/os/Syscall.h>

#include <cstdint>

namespace fixy::process::detail {

namespace os = ::foundation::os;

ProcessId current_process_(::fixy::GrantKey<::fixy::atom::syscall::SyscallId::getpid> key) noexcept {
    return static_cast<ProcessId>(static_cast<std::uint32_t>(os::raw_syscall(::fixy::granted_call(key))));
}

ThreadId current_thread_(::fixy::GrantKey<::fixy::atom::syscall::SyscallId::gettid> key) noexcept {
    return static_cast<ThreadId>(static_cast<std::uint32_t>(os::raw_syscall(::fixy::granted_call(key))));
}

UserId current_user_(::fixy::GrantKey<::fixy::atom::syscall::SyscallId::geteuid> key) noexcept {
    return static_cast<UserId>(static_cast<std::uint32_t>(os::raw_syscall(::fixy::granted_call(key))));
}

}  // namespace fixy::process::detail
