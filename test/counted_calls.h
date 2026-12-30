#pragma once

// System calls of a stated number, for a test that counts the calls of each number.
//
// A door of the base chooses its own system call.  A read of a file, for example, can be a
// read or a pread64.  A test of the counter of each call needs exactly one call of one
// number, so it makes the call itself.  The C library owns the program break, so the calls
// of brk go through its functions.

#include <fixy/Core.h>
#include <foundation/Quarantine.h>

#include <cstddef>
#include <cstdint>

namespace crucible::test {

// The arguments of the calls that a filter of a test refuses.  No other call of a test has
// them.
inline constexpr std::uint32_t kRefusedBytes = 0x5A5A000;
inline constexpr std::uint32_t kRefusedPlace = 0x2A5A5000;

// The two ends of a connected pair of stream sockets.
struct SocketPair final {
    int sender = -1;
    int receiver = -1;
};

}  // namespace crucible::test

CRUCIBLE_I_KNOW_WHAT_IM_DOING("PROBE[calls-of-one-number]: a door of the base chooses its own system call, and the test needs one call of each number")
#include <fcntl.h>
#include <linux/openat2.h>
#include <sys/mman.h>
#include <sys/socket.h>
#include <sys/syscall.h>
#include <sys/uio.h>
#include <unistd.h>

namespace crucible::test {

// A connected pair, or a pair with two negative ends when the kernel gives none.
[[nodiscard]] inline SocketPair open_a_pair() noexcept {
    int ends[2]{-1, -1};
    static_cast<void>(::syscall(SYS_socketpair, AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0, ends));
    return SocketPair{.sender = ends[0], .receiver = ends[1]};
}

// True when both ends of pair closed.
[[nodiscard]] inline bool close_the_pair(SocketPair pair) noexcept {
    return ::syscall(SYS_close, pair.sender) == 0 && ::syscall(SYS_close, pair.receiver) == 0;
}

// A descriptor of /dev/null by one call of openat, and by one of openat2, or a negative number.
[[nodiscard]] inline int open_by_openat() noexcept {
    return ::fixy::wrapping_narrow<int>(::syscall(SYS_openat, AT_FDCWD, "/dev/null", O_RDONLY | O_CLOEXEC, 0));
}
[[nodiscard]] inline int open_by_openat2() noexcept {
    ::open_how how{};
    how.flags = O_RDONLY | O_CLOEXEC;
    return ::fixy::wrapping_narrow<int>(::syscall(SYS_openat2, AT_FDCWD, "/dev/null", &how, sizeof how));
}

// True when one call of close closed descriptor.
[[nodiscard]] inline bool close_one(int descriptor) noexcept { return ::syscall(SYS_close, descriptor) == 0; }

// One turn of calls: a page that comes and goes, a munmap that runs and fails, a brk that
// moves nothing, and four bytes through the pair in each way that the hub counts.  True when
// each call gave what it must.
[[nodiscard]] inline bool make_a_turn_of_calls(SocketPair pair) noexcept {
    char bytes[4]{'a', 'b', 'c', 'd'};
    ::iovec part{.iov_base = bytes, .iov_len = sizeof bytes};
    ::msghdr message{};
    message.msg_iov = &part;
    message.msg_iovlen = 1;
    long const page = ::syscall(SYS_mmap, nullptr, 4096L, PROT_READ, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0L);
    return page > 0 && ::syscall(SYS_munmap, page, 4096L) == 0 && ::syscall(SYS_munmap, 1L, 4096L) == -1
        && ::brk(::sbrk(0)) == 0 && ::syscall(SYS_write, pair.sender, bytes, sizeof bytes) == 4
        && ::syscall(SYS_read, pair.receiver, bytes, sizeof bytes) == 4
        && ::syscall(SYS_writev, pair.sender, &part, 1) == 4 && ::syscall(SYS_readv, pair.receiver, &part, 1) == 4
        && ::syscall(SYS_sendto, pair.sender, bytes, sizeof bytes, 0, nullptr, 0) == 4
        && ::syscall(SYS_recvfrom, pair.receiver, bytes, sizeof bytes, 0, nullptr, nullptr) == 4
        && ::syscall(SYS_sendmsg, pair.sender, &message, 0) == 4
        && ::syscall(SYS_recvmsg, pair.receiver, &message, 0) == 4;
}

// True when the filter of the test refused each of calls calls of munmap and of brk.
//
// The C library keeps the result of brk as the program break, also the error of a refused
// call.  So the first sbrk reads the true break, the second one shows the error, and the last
// brk puts the true break back.  No other thread can take memory from the C library during
// the call.
[[nodiscard]] inline bool make_refused_calls(std::uint64_t calls) noexcept {
    void* const place = __builtin_bit_cast(void*, std::uint64_t{kRefusedPlace});
    void* const true_break = ::sbrk(0);
    bool is_refused = true;
    for (std::uint64_t call = 0; call < calls; ++call) {
        is_refused = is_refused && ::syscall(SYS_munmap, 0L, std::uint64_t{kRefusedBytes}) == -1;
        is_refused = ::brk(place) == 0 && ::sbrk(0) != true_break && is_refused;
    }
    return ::brk(true_break) == 0 && is_refused;
}

// True when a call sent four bytes to the other end of sender.
[[nodiscard]] inline bool send_four_bytes(int sender) noexcept {
    return ::syscall(SYS_sendto, sender, "abcd", 4L, 0, nullptr, 0) == 4;
}

// Waits for four bytes in one call of read, or of recvfrom.  True when they came.
[[nodiscard]] inline bool read_four_bytes(int receiver) noexcept {
    char bytes[4]{};
    return ::syscall(SYS_read, receiver, bytes, sizeof bytes) == 4;
}
[[nodiscard]] inline bool receive_four_bytes(int receiver) noexcept {
    char bytes[4]{};
    return ::syscall(SYS_recvfrom, receiver, bytes, sizeof bytes, 0, nullptr, nullptr) == 4;
}

// The number of the call of name in the header of the kernel, or no value for a name that
// this list lacks.
[[nodiscard]] inline ::fixy::Option<std::uint64_t> number_in_the_kernel(::fixy::TextView name) noexcept {
#define CRUCIBLE_TEST_NUMBER_OF(call) \
    if (name == #call) return ::fixy::some(std::uint64_t{SYS_##call});
    CRUCIBLE_TEST_NUMBER_OF(read)
    CRUCIBLE_TEST_NUMBER_OF(readv)
    CRUCIBLE_TEST_NUMBER_OF(write)
    CRUCIBLE_TEST_NUMBER_OF(writev)
    CRUCIBLE_TEST_NUMBER_OF(sendto)
    CRUCIBLE_TEST_NUMBER_OF(sendmsg)
    CRUCIBLE_TEST_NUMBER_OF(recvfrom)
    CRUCIBLE_TEST_NUMBER_OF(recvmsg)
    CRUCIBLE_TEST_NUMBER_OF(socket)
    CRUCIBLE_TEST_NUMBER_OF(openat)
    CRUCIBLE_TEST_NUMBER_OF(openat2)
    CRUCIBLE_TEST_NUMBER_OF(close)
    CRUCIBLE_TEST_NUMBER_OF(mmap)
    CRUCIBLE_TEST_NUMBER_OF(munmap)
    CRUCIBLE_TEST_NUMBER_OF(brk)
    CRUCIBLE_TEST_NUMBER_OF(futex)
    CRUCIBLE_TEST_NUMBER_OF(clone)
    CRUCIBLE_TEST_NUMBER_OF(clone3)
#undef CRUCIBLE_TEST_NUMBER_OF
    return ::fixy::none;
}

}  // namespace crucible::test
CRUCIBLE_END_I_KNOW_WHAT_IM_DOING
