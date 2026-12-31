#pragma once

// A limit of the size of a file, for a test of a write that the kernel cuts or refuses.  The test runs the
// limit in a child process, so the limit ends with the child.
//
// A write that starts before the limit moves the bytes up to it, and the kernel gives their count and no
// error.  A write that starts at the limit gives EFBIG.

#include <foundation/Quarantine.h>

#include <cstdint>

CRUCIBLE_I_KNOW_WHAT_IM_DOING("ORACLE[limit-the-size-of-a-file]: a limit of the process makes the kernel write a part of a buffer and give no error")
#include <signal.h>
#include <sys/resource.h>

namespace crucible::test {

// Limits the size of each file that the process writes, until lift_file_size_limit.  A write past the limit
// then gives its error, and the process gets no SIGXFSZ, which would end it.
[[nodiscard]] inline bool limit_file_size(std::uint64_t bytes) noexcept {
    ::rlimit limit{};
    if (::getrlimit(RLIMIT_FSIZE, &limit) != 0) return false;
    limit.rlim_cur = bytes;
    return ::signal(SIGXFSZ, SIG_IGN) != SIG_ERR && ::setrlimit(RLIMIT_FSIZE, &limit) == 0;
}

// Ends the limit of limit_file_size in the process of the number.  A parent lifts the limit of its child.
[[nodiscard]] inline bool lift_file_size_limit(std::uint32_t process) noexcept {
    ::rlimit limit{};
    int const number = static_cast<int>(process);
    if (::prlimit(number, RLIMIT_FSIZE, nullptr, &limit) != 0) return false;
    limit.rlim_cur = limit.rlim_max;
    return ::prlimit(number, RLIMIT_FSIZE, &limit, nullptr) == 0;
}

}  // namespace crucible::test
CRUCIBLE_END_I_KNOW_WHAT_IM_DOING
