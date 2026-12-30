// The door file of the wake word (foundation/os/WakeWord.h): the futex wake of
// the cold wake, and the futex wait and wake of the word waits.  It issues the
// raw primitive of foundation/os/Syscall.h, and foundation/os/FutexWords.h
// gives the words of the call, so this file includes no system header.

#include <foundation/os/WakeWord.h>

#include <foundation/NoObject.h>
#include <foundation/core/Atomic.h>
#include <foundation/core/Fatal.h>
#include <foundation/os/Errno.h>
#include <foundation/os/FutexWords.h>
#include <foundation/os/Syscall.h>

#include <cstdint>

namespace foundation::os {

namespace detail {

// The source of the key of the futex call of this file (SyscallKey of
// foundation/os/Syscall.h).  A notifier in the allocator runs with no context,
// so no mint takes the key from one.  The class is defined only in this file,
// so only this file makes the key.  No object of the class exists.
class WakeWordKey final : ::foundation::NoObject<WakeWordKey> {
public:
    [[nodiscard]] static constexpr SyscallKey<Syscall::futex> make_() noexcept { return SyscallKey<Syscall::futex>{}; }
};

}  // namespace detail

void WakeWord::issue_wake_() const noexcept {
    // A wake of one waiter on a word of the process gives the count of the
    // woken waiters, and no error, so the answer is not read.
    long const answer = raw_syscall(detail::WakeWordKey::make_(), Word{static_cast<void const*>(&word_)},
                                    Word{kFutexWakePrivate}, Word{1U});
    static_cast<void>(answer);
    static_cast<void>(wakes_.fetch_add_acq_rel(1U));
}

void wait_word_while(core::Atomic<std::uint32_t> const& word, std::uint32_t value) noexcept {
    // A wait with no deadline has the address zero in the fourth word, and
    // the bitset in the sixth word matches each wake.
    long const answer =
        raw_syscall(detail::WakeWordKey::make_(), Word{static_cast<void const*>(&word)}, Word{kFutexWaitBitsetPrivate},
                    Word{value}, Word{}, Word{}, Word{kFutexBitsetMatchAny});
    // Zero is a wake, eagain is a word that held another value, and eintr is
    // a signal.  Each other answer is a defect, because the word belongs to
    // the process and the wait has no deadline.
    bool const is_end_of_wait =
        answer == 0 || answer == -static_cast<long>(Errno::eagain) || answer == -static_cast<long>(Errno::eintr);
    if (!is_end_of_wait) {
        core::fatal("foundation: the kernel refused a futex wait on a word of the process, with the answer {}", answer);
    }
}

void wait_word_briefly(core::Atomic<std::uint32_t> const& word, std::uint32_t value, Nap nap) noexcept {
    KernelTimespec const time{.seconds = 0, .nanoseconds = std::int64_t{nap.microseconds()} * 1000};
    long const answer = raw_syscall(detail::WakeWordKey::make_(), Word{static_cast<void const*>(&word)},
                                    Word{kFutexWaitPrivate}, Word{value}, Word{static_cast<void const*>(&time)});
    // The answers of wait_word_while, and etimedout for the end of the nap.
    bool const is_end_of_nap = answer == 0 || answer == -static_cast<long>(Errno::eagain)
                            || answer == -static_cast<long>(Errno::eintr)
                            || answer == -static_cast<long>(Errno::etimedout);
    if (!is_end_of_nap) {
        core::fatal("foundation: the kernel refused a futex wait with a time on a word of the process, with the "
                    "answer {}",
                    answer);
    }
}

void wake_word_waiters(core::Atomic<std::uint32_t> const& word) noexcept {
    // A wake on a word of the process gives the count of the woken waiters,
    // and no error, so the answer is not read.
    long const answer = raw_syscall(detail::WakeWordKey::make_(), Word{static_cast<void const*>(&word)},
                                    Word{kFutexWakePrivate}, Word{0x7FFFFFFFU});
    static_cast<void>(answer);
}

}  // namespace foundation::os
