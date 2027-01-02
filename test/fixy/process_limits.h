#pragma once

// Three limits of a process, for a test of what the kernel does at them.  The test sets a limit in a child
// process, so the limit ends with the child.
//
// Size of a file
//   A write that starts before the limit moves the bytes up to it, and the kernel gives their count and no
//   error.  A write that starts at the limit gives EFBIG.
//
// Open files
//   Each new descriptor has a number below the limit.  An open with no such number gives EMFILE.
//
// Data
//   The kernel counts the bytes of each private map that the process can write.  Past the limit, it refuses each new such
//   map and each grant of the right to write.  The limit can lie below the bytes of the process.
//   AddressSanitizer and ThreadSanitizer map memory during the run, and they end a process whose map the kernel refuses.  So
//   a test sets this limit only where kHasMapsOfSanitizer is false.

#include <fixy/Core.h>
#include <foundation/Quarantine.h>

#include <cstdint>

CRUCIBLE_I_KNOW_WHAT_IM_DOING("ORACLE[limits-of-the-process]: a limit of the process makes the kernel write a part of a buffer or refuse an open")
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
    int const number = ::fixy::wrapping_narrow<int>(process);
    if (::prlimit(number, RLIMIT_FSIZE, nullptr, &limit) != 0) return false;
    limit.rlim_cur = limit.rlim_max;
    return ::prlimit(number, RLIMIT_FSIZE, &limit, nullptr) == 0;
}

// Limits the number of each new descriptor of the process to the numbers below count.
[[nodiscard]] inline bool limit_open_files(std::uint64_t count) noexcept {
    ::rlimit limit{};
    if (::getrlimit(RLIMIT_NOFILE, &limit) != 0) return false;
    limit.rlim_cur = count;
    return ::setrlimit(RLIMIT_NOFILE, &limit) == 0;
}

#if defined(__SANITIZE_ADDRESS__) || defined(__SANITIZE_THREAD__)
inline constexpr bool kHasMapsOfSanitizer = true;
#else
inline constexpr bool kHasMapsOfSanitizer = false;
#endif

// Limits the bytes that the process can write in its private maps.
[[nodiscard]] inline bool limit_data_of_process(std::uint64_t bytes) noexcept {
    ::rlimit limit{};
    if (::getrlimit(RLIMIT_DATA, &limit) != 0) return false;
    limit.rlim_cur = bytes;
    return ::setrlimit(RLIMIT_DATA, &limit) == 0;
}

}  // namespace crucible::test
CRUCIBLE_END_I_KNOW_WHAT_IM_DOING
