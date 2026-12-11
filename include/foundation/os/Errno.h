#pragma once

// The error type of the Os family: the error number of the kernel, and the
// read of a word of the raw system call primitive into a Result.
//
// Each door of include/foundation/os, src/foundation/os, include/fixy/os and
// src/fixy/os returns a foundation::core::Result whose error is Errno.  The
// door reads the word of raw_syscall (foundation/os/Syscall.h) with
// result_of, so the door has no errno and no branch of its own on the sign
// of the word.
//
// This header is in the layer F0_doors of utils/rule-table.txt, above the
// families of foundation/core.

#include <foundation/ByteSeal.h>
#include <foundation/Linear.h>
#include <foundation/Platform.h>
#include <foundation/core/Choice.h>

#include <cstdint>

namespace foundation::os {

// An error number of the kernel, from 1 to 4095.  The names are the names of
// asm-generic/errno.h in lower case, which x86_64 and aarch64 both use.  The
// door file src/foundation/os/Errno.cpp compares each value with that
// header.  A number that no name gives, for example from a newer kernel, is
// a value of the enumeration too (open_values of foundation/ByteSeal.h).
enum class[[= ::foundation::core::open_values{}]] Errno : std::uint16_t {
    eperm = 1,
    enoent = 2,
    esrch = 3,
    eintr = 4,
    eio = 5,
    enxio = 6,
    e2big = 7,
    enoexec = 8,
    ebadf = 9,
    echild = 10,
    eagain = 11,
    enomem = 12,
    eacces = 13,
    efault = 14,
    enotblk = 15,
    ebusy = 16,
    eexist = 17,
    exdev = 18,
    enodev = 19,
    enotdir = 20,
    eisdir = 21,
    einval = 22,
    enfile = 23,
    emfile = 24,
    enotty = 25,
    etxtbsy = 26,
    efbig = 27,
    enospc = 28,
    espipe = 29,
    erofs = 30,
    emlink = 31,
    epipe = 32,
    edom = 33,
    erange = 34,
    edeadlk = 35,
    enametoolong = 36,
    enolck = 37,
    enosys = 38,
    enotempty = 39,
    eloop = 40,
    enomsg = 42,
    eidrm = 43,
    echrng = 44,
    el2nsync = 45,
    el3hlt = 46,
    el3rst = 47,
    elnrng = 48,
    eunatch = 49,
    enocsi = 50,
    el2hlt = 51,
    ebade = 52,
    ebadr = 53,
    exfull = 54,
    enoano = 55,
    ebadrqc = 56,
    ebadslt = 57,
    ebfont = 59,
    enostr = 60,
    enodata = 61,
    etime = 62,
    enosr = 63,
    enonet = 64,
    enopkg = 65,
    eremote = 66,
    enolink = 67,
    eadv = 68,
    esrmnt = 69,
    ecomm = 70,
    eproto = 71,
    emultihop = 72,
    edotdot = 73,
    ebadmsg = 74,
    eoverflow = 75,
    enotuniq = 76,
    ebadfd = 77,
    eremchg = 78,
    elibacc = 79,
    elibbad = 80,
    elibscn = 81,
    elibmax = 82,
    elibexec = 83,
    eilseq = 84,
    erestart = 85,
    estrpipe = 86,
    eusers = 87,
    enotsock = 88,
    edestaddrreq = 89,
    emsgsize = 90,
    eprototype = 91,
    enoprotoopt = 92,
    eprotonosupport = 93,
    esocktnosupport = 94,
    eopnotsupp = 95,
    epfnosupport = 96,
    eafnosupport = 97,
    eaddrinuse = 98,
    eaddrnotavail = 99,
    enetdown = 100,
    enetunreach = 101,
    enetreset = 102,
    econnaborted = 103,
    econnreset = 104,
    enobufs = 105,
    eisconn = 106,
    enotconn = 107,
    eshutdown = 108,
    etoomanyrefs = 109,
    etimedout = 110,
    econnrefused = 111,
    ehostdown = 112,
    ehostunreach = 113,
    ealready = 114,
    einprogress = 115,
    estale = 116,
    euclean = 117,
    enotnam = 118,
    enavail = 119,
    eisnam = 120,
    eremoteio = 121,
    edquot = 122,
    enomedium = 123,
    emediumtype = 124,
    ecanceled = 125,
    enokey = 126,
    ekeyexpired = 127,
    ekeyrevoked = 128,
    ekeyrejected = 129,
    eownerdead = 130,
    enotrecoverable = 131,
    erfkill = 132,
    ehwpoison = 133,
    // The path names a file of a type that the open does not take.  Linux 7.2
    // added the number, and a door that reads the type of a file itself gives
    // it on each release (the opened descriptor of fixy/os/Fd.h).
    eftype = 134,
};

// The largest error number that the kernel returns.  A word from
// -kLargestErrno to -1 is an error, and each other word is a value.
inline constexpr long kLargestErrno = 4095;

// The error of a word of the kernel that is an error: a word from
// -kLargestErrno to -1, as raw_syscall and the floor doors of
// src/foundation/os/Intercepted.cpp give it.  The one cast of such a word.
[[nodiscard]] constexpr Errno error_of_word(long word) noexcept {
    CRUCIBLE_FATAL_INVARIANT(word < 0 && word >= -kLargestErrno);
    return static_cast<Errno>(-word);
}

// The error of a code that a function of the C library gives as its result,
// such as a call of <pthread.h>: a number from 1 to kLargestErrno.  The
// numbers of the C library are the asm-generic numbers of Errno on x86_64 and
// aarch64.
[[nodiscard]] constexpr Errno error_of_code(int code) noexcept {
    CRUCIBLE_FATAL_INVARIANT(code > 0 && code <= kLargestErrno);
    return static_cast<Errno>(code);
}

// The value or the error of a word that raw_syscall returned.
[[nodiscard]] constexpr core::Result<std::uint64_t, Errno> result_of(long word) noexcept {
    if (word < 0 && word >= -kLargestErrno) {
        return core::err(error_of_word(word));
    }
    return static_cast<std::uint64_t>(word);
}

// The number of an open descriptor: an int that is not negative.  The door of
// a borrow gives one for a current borrow (HandleDoor of fixy/os/Handle.h), and
// each floor door of a descriptor takes one, so no floor door tests its number
// again.  admit is the one test: a negative number, such as the number of a
// stale or an empty borrow, gives ebadf.
class OpenNumber final {
    int number_ = 0;
    // No copy of bytes builds a number, so the floor doors meet no negative
    // number, such as the current directory (foundation/ByteSeal.h).
    [[no_unique_address]] ::foundation::lifetime::byte_seal seal_{};

    constexpr explicit OpenNumber(int number) noexcept : number_{number} {}

public:
    // Gives a Result of an OpenNumber.  The return type is deduced, so the
    // Result is named only where this class is complete.
    [[nodiscard]] static constexpr auto admit(int number) noexcept {
        using Admitted = core::Result<OpenNumber, Errno>;
        if (number < 0) return Admitted{core::err(Errno::ebadf)};
        return Admitted{OpenNumber{number}};
    }

    // The int of the kernel, for a raw call of a door file.
    [[nodiscard]] constexpr int raw() const noexcept { return number_; }
};

// The error of a result, or the unit for a value.  A door whose call gives no
// value that the caller reads, such as a call that gives zero on success,
// returns this result.
template <class T>
[[nodiscard]] constexpr core::Result<core::Unit, Errno> unit_of(core::Result<T, Errno> const& result) noexcept {
    return result.match(
        [](T const&) noexcept -> core::Result<core::Unit, Errno> { return core::Unit{}; },
        [](Errno const& error) noexcept -> core::Result<core::Unit, Errno> { return core::err(error); });
}

// The error or the unit of a word that raw_syscall returned.
[[nodiscard]] constexpr core::Result<core::Unit, Errno> unit_of(long word) noexcept { return unit_of(result_of(word)); }

// Issues CALL until the kernel gives a value or an error other than eintr, and
// gives that value or that error.  CALL() returns the word of raw_syscall.  A
// signal whose handler has no SA_RESTART interrupts a call that waits, such as
// an open of a FIFO with no writer, and the call gives eintr.  The loop starts
// the call again with no bound, as each door of the base does, so a signal
// fails no call.  CALL holds no linear value by value (HoldsNoLinearValue of
// foundation/Linear.h): the door calls it and ends it, and a call is no
// consume.  Complexity: one call, and one more for each signal.
template <class Call>
    requires ::foundation::linear::HoldsNoLinearValue<Call>
[[nodiscard]] constexpr core::Result<std::uint64_t, Errno> result_of_restarted(Call call) noexcept {
    constexpr long kInterrupted = -static_cast<long>(Errno::eintr);
    long word = kInterrupted;
    while (word == kInterrupted) {
        word = ::foundation::linear::call_lent(call);
    }
    return result_of(word);
}

// A CALL that holds a linear value by value binds to this overload, so the
// refusal gives its reason.
template <class Call>
    requires(!::foundation::linear::HoldsNoLinearValue<Call>)
void result_of_restarted(Call call) = delete(CRUCIBLE_LINEAR_BODY_REFUSAL);

// The error number of the kernel as an int, for a report or for an error value
// that keeps the number.
[[nodiscard]] constexpr int error_number(Errno error) noexcept { return static_cast<int>(error); }

// The error number of the kernel in a result of a door, or 0 for a value.
// No error number of the kernel is 0.
template <class T>
[[nodiscard]] constexpr int error_number_of(core::Result<T, Errno> const& result) noexcept {
    return result.match([](T const&) noexcept { return 0; },
                        [](Errno const& error) noexcept { return error_number(error); });
}

}  // namespace foundation::os
