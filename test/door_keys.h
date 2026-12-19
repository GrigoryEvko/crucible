#pragma once

// The grant keys of the system call doors for the tests.
//
// Each helper and each door of fixy/os/Sched.h, fixy/os/CpuPinned.h and
// fixy/os/Pages.h takes the grant key of each call that it issues
// (fixy/os/GrantKey.h).  A test of a door makes its keys from the grant set of
// the tests, which holds each call of the three door headers.

#include <fixy/Core.h>
#include <fixy/atoms/Syscall.h>
#include <fixy/os/GrantKey.h>

namespace crucible::test {

// The calls of the door headers that the tests issue.
using door_call_atoms = ::fixy::Pack<::fixy::atom::syscall::per<::fixy::atom::syscall::SyscallId::sched_setaffinity>,
                                     ::fixy::atom::syscall::per<::fixy::atom::syscall::SyscallId::sched_getaffinity>,
                                     ::fixy::atom::syscall::per<::fixy::atom::syscall::SyscallId::sched_setattr>,
                                     ::fixy::atom::syscall::per<::fixy::atom::syscall::SyscallId::sched_getattr>,
                                     ::fixy::atom::syscall::per<::fixy::atom::syscall::SyscallId::sched_setscheduler>,
                                     ::fixy::atom::syscall::per<::fixy::atom::syscall::SyscallId::setpriority>,
                                     ::fixy::atom::syscall::per<::fixy::atom::syscall::SyscallId::mlock>,
                                     ::fixy::atom::syscall::per<::fixy::atom::syscall::SyscallId::mlock2>,
                                     ::fixy::atom::syscall::per<::fixy::atom::syscall::SyscallId::munlock>,
                                     ::fixy::atom::syscall::per<::fixy::atom::syscall::SyscallId::madvise>,
                                     ::fixy::atom::syscall::per<::fixy::atom::syscall::SyscallId::mincore>,
                                     ::fixy::atom::syscall::per<::fixy::atom::syscall::SyscallId::prctl>>;

}  // namespace crucible::test

// The grant set of the tests (the grant sets of fixy/os/GrantKey.h).
template <>
struct fixy::GrantSet<crucible::test::door_call_atoms> final {
    static constexpr bool is_stated = true;
};

namespace crucible::test {

// The enumeration of the calls of the catalog.
using DoorCall = ::fixy::atom::syscall::SyscallId;

// The grant key of the call S from the grant set of the tests.
template <DoorCall S>
inline constexpr ::fixy::GrantKey<S> door_key_v = ::fixy::mint_grant_key<S, door_call_atoms>();

}  // namespace crucible::test
